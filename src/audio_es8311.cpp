#include "audio.h"
#include "syrinx.h"

#include <Arduino.h>
#include <ESP_I2S.h>
#include <Wire.h>
#include <string.h>

#include "board_config.h"
#include "es8311.h"

#define BLOCK_LEN 256
#define AUDIO_TASK_PRIO 3
#define AUDIO_TASK_CORE 1
#define CODEC_VOLUME 85

static I2SClass s_i2s;
static es8311_handle_t s_codec = nullptr;
static bool s_ready = false;
static volatile bool s_running = false;
static volatile bool s_idleAck = true;
static volatile float s_volume = 0.0f;
static volatile float s_load = 0.0f;

static float s_floatBuf[BLOCK_LEN];
static int16_t s_pcm[2][BLOCK_LEN * 2];
static int16_t s_silence[BLOCK_LEN * 2];
static uint8_t s_which = 0;

static void audioFault(const char* reason) {
    s_ready = false;
    s_running = false;
    s_idleAck = true;
    s_load = 1.0f;
    if (s_codec) es8311_voice_mute(s_codec, true);
    digitalWrite(board::PA_CTRL, LOW);
    Serial.printf("audio fault: %s\n", reason);
}

static bool waitAudioIdle() {
    for (int i = 0; i < 60 && !s_idleAck; i++) delay(5);
    return s_idleAck;
}

static bool writeSilence() {
    return s_i2s.write((const uint8_t*)s_silence, sizeof(s_silence)) == sizeof(s_silence);
}

static bool startPlaybackBus() {
    s_i2s.setPins(board::I2S_BCLK, board::I2S_LRCK, board::I2S_DOUT, -1, board::I2S_MCLK);
    return s_i2s.begin(I2S_MODE_STD, AUDIO_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT,
                       I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
}

static bool ensureCodecHandle() {
    if (!s_codec) {
        s_codec = es8311_create(0, ES8311_ADDRRES_0);
    }
    return s_codec != nullptr;
}

static bool codecInit() {
    if (!ensureCodecHandle()) return false;

    const es8311_clock_config_t clock = {
        .mclk_inverted = false,
        .sclk_inverted = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency = AUDIO_SAMPLE_RATE * 256,
        .sample_frequency = AUDIO_SAMPLE_RATE,
    };
    if (es8311_init(s_codec, &clock, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
        return false;
    }
    if (es8311_microphone_config(s_codec, false) != ESP_OK) return false;
    if (es8311_voice_volume_set(s_codec, CODEC_VOLUME, nullptr) != ESP_OK) return false;
    return es8311_voice_mute(s_codec, true) == ESP_OK;
}

bool audioConfigureCodecForMic(uint32_t sampleRate) {
    if (!ensureCodecHandle()) return false;

    const es8311_clock_config_t clock = {
        .mclk_inverted = false,
        .sclk_inverted = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency = (int)(sampleRate * 256),
        .sample_frequency = (int)sampleRate,
    };
    if (es8311_init(s_codec, &clock, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
        return false;
    }
    if (es8311_microphone_config(s_codec, false) != ESP_OK) return false;
    if (es8311_microphone_gain_set(s_codec, ES8311_MIC_GAIN_30DB) != ESP_OK) return false;
    if (es8311_voice_mute(s_codec, true) != ESP_OK) return false;
    digitalWrite(board::PA_CTRL, LOW);
    return true;
}

static void audioTask(void*) {
    const float blockUs = (float)BLOCK_LEN * 1e6f / (float)AUDIO_SAMPLE_RATE;
    const size_t blockBytes = BLOCK_LEN * 2 * sizeof(int16_t);
    while (true) {
        if (!s_running) {
            s_idleAck = true;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        s_idleAck = false;

        const uint32_t t0 = micros();
        syrinxRender(s_floatBuf, BLOCK_LEN);
        int16_t* out = s_pcm[s_which];
        s_which ^= 1;
        const float vol = s_volume;
        for (int i = 0; i < BLOCK_LEN; i++) {
            float sample = s_floatBuf[i] * vol;
            if (sample > 1.0f) sample = 1.0f;
            else if (sample < -1.0f) sample = -1.0f;
            const int16_t pcm = (int16_t)lroundf(sample * 32767.0f);
            out[i * 2] = pcm;
            out[i * 2 + 1] = pcm;
        }
        const float used = (float)(micros() - t0) / blockUs;
        s_load = s_load * 0.9f + used * 0.1f;

        if (s_i2s.write((const uint8_t*)out, blockBytes) != blockBytes) {
            audioFault("I2S write failed");
        }
    }
}

void audioInit() {
    syrinxInit(AUDIO_SAMPLE_RATE);
    memset(s_silence, 0, sizeof(s_silence));

    pinMode(board::PA_CTRL, OUTPUT);
    digitalWrite(board::PA_CTRL, LOW);
    Wire.begin(board::IIC_SDA, board::IIC_SCL);

    const bool i2sOk = startPlaybackBus();
    if (!i2sOk) {
        Serial.println("audio: I2S init failed");
        return;
    }
    if (!codecInit()) {
        Serial.println("audio: ES8311 init failed");
        return;
    }

    const BaseType_t created = xTaskCreatePinnedToCore(
        audioTask, "audioTask", 6144, nullptr, AUDIO_TASK_PRIO, nullptr, AUDIO_TASK_CORE);
    if (created != pdPASS) {
        audioFault("cannot create render task");
        return;
    }

    s_ready = true;
    Serial.println("audio: ES8311 22050 Hz stereo ready");
}

void audioSetRunning(bool on) {
    if (!s_ready || on == s_running) return;
    if (on) {
        if (!waitAudioIdle()) {
            audioFault("resume idle timeout");
            return;
        }
        if (!writeSilence()) {
            audioFault("resume I2S prime failed");
            return;
        }
        es8311_voice_mute(s_codec, false);
        digitalWrite(board::PA_CTRL, HIGH);
        s_running = true;
        return;
    }

    s_running = false;
    if (!waitAudioIdle()) {
        audioFault("pause idle timeout");
        return;
    }
    syrinxPanic();
    if (!writeSilence()) {
        audioFault("pause I2S silence failed");
        return;
    }
    es8311_voice_mute(s_codec, true);
    digitalWrite(board::PA_CTRL, LOW);
}

void audioEnterSafeSilence() {
    s_running = false;
    if (!waitAudioIdle()) Serial.println("audio: safe silence idle timeout");
    syrinxPanic();
    if (s_ready && !writeSilence()) Serial.println("audio: safe silence prime failed");
    if (s_codec) es8311_voice_mute(s_codec, true);
    digitalWrite(board::PA_CTRL, LOW);
    s_ready = false;
    s_i2s.end();
}

bool audioRestorePlayback() {
    if (s_ready) return true;
    if (!startPlaybackBus()) {
        audioFault("restore I2S init failed");
        return false;
    }
    if (!codecInit()) {
        s_i2s.end();
        audioFault("restore ES8311 init failed");
        return false;
    }
    s_ready = true;
    if (!writeSilence()) {
        audioFault("restore I2S silence failed");
        s_i2s.end();
        return false;
    }
    es8311_voice_mute(s_codec, true);
    digitalWrite(board::PA_CTRL, LOW);
    s_running = false;
    s_idleAck = true;
    return true;
}

void audioSetVolume(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    s_volume = v;
}

float audioGetVolume() { return s_volume; }
float audioGetLoad() { return s_load; }
