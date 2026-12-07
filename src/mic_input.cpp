#include "mic_input.h"

#include <Arduino.h>
#include <ESP_I2S.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "board_config.h"

#define WARMUP_MS 150

static I2SClass s_rx(I2S_NUM_1);
static uint8_t* s_window = nullptr;
static int16_t s_raw[2048];

uint8_t* micWindowBuffer() {
    if (s_window == nullptr) {
        s_window = (uint8_t*)heap_caps_malloc(MIC_WINDOW_BYTES,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return s_window;
}

size_t micRecordWindow(uint32_t sampleRate, uint32_t ms, uint8_t* out, size_t capacity,
                       void (*onProgress)()) {
    if (sampleRate != MIC_SAMPLE_RATE || out == nullptr || ms == 0) return 0;
    const size_t expected = (size_t)(((uint64_t)sampleRate * ms * sizeof(int16_t)) / 1000);
    if (expected == 0 || expected > MIC_WINDOW_BYTES || capacity < expected) return 0;
    uint8_t* window = micWindowBuffer();
    if (window == nullptr) return 0;

    size_t produced = 0;
    int32_t peak = 0;
    double sumSq = 0.0;
    int64_t sumVal = 0;

    // Stop 22.05 kHz TX bus and mute speaker before switching shared ES8311 clocks to 48 kHz.
    audioEnterSafeSilence();
    s_rx.setPins(board::I2S_BCLK, board::I2S_LRCK, -1, board::I2S_DIN, board::I2S_MCLK);
    s_rx.setTimeout(1000);
    if (!s_rx.begin(I2S_MODE_STD, sampleRate, I2S_DATA_BIT_WIDTH_16BIT,
                    I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
        Serial.println("mic: I2S RX init failed");
        goto finish;
    }
    if (!audioConfigureCodecForMic(sampleRate)) {
        Serial.println("mic: ES8311 mic config failed");
        goto finish;
    }

    {
        const size_t totalFrames = expected / sizeof(int16_t);
        const size_t warmupFrames = sampleRate * WARMUP_MS / 1000;
        const uint32_t deadline = millis() + ms + 3000;
        size_t capturedFrames = 0;
        size_t discardedFrames = 0;
        while (capturedFrames < totalFrames) {
            if (onProgress) onProgress();
            if ((int32_t)(millis() - deadline) >= 0) {
                Serial.println("mic: capture timeout");
                goto finish;
            }
            const size_t bytes = s_rx.readBytes((char*)s_raw, sizeof(s_raw));
            if (bytes == 0 || bytes % 2 != 0) {
                Serial.printf("mic: RX read failed, bytes=%u error=%d\n",
                              (unsigned)bytes, s_rx.lastError());
                goto finish;
            }
            const size_t frames = bytes / 2;
            for (size_t i = 0; i < frames && capturedFrames < totalFrames; i++) {
                const int16_t sample = s_raw[i];
                if (discardedFrames < warmupFrames) {
                    discardedFrames++;
                    continue;
                }
                memcpy(window + capturedFrames * sizeof(int16_t), &sample, sizeof(sample));
                const int32_t absVal = abs((int32_t)sample);
                if (absVal > peak) peak = absVal;
                sumVal += sample;
                sumSq += (double)sample * (double)sample;
                capturedFrames++;
            }
        }
        produced = expected;
    }

finish:
    s_rx.end();
    if (!audioRestorePlayback()) {
        Serial.println("mic: playback restore failed");
        return 0;
    }
    if (produced != 0) {
        if (out != window) memcpy(out, window, produced);
        const size_t samples = produced / sizeof(int16_t);
        const int32_t rms = (int32_t)lround(sqrt(sumSq / (double)samples));
        const int32_t dc = (int32_t)(sumVal / (int64_t)samples);
        Serial.printf("mic: ES8311 captured %u bytes at %lu Hz peak=%ld rms=%ld dc=%ld\n",
                      (unsigned)produced, (unsigned long)sampleRate,
                      (long)peak, (long)rms, (long)dc);
    }
    return produced;
}

bool micRunSelfTest() {
    Serial.println("MIC_TEST_BEGIN");
    uint8_t* window = micWindowBuffer();
    if (!window) {
        Serial.println("MIC_TEST_ERROR no_psram_buffer");
        return false;
    }
    const size_t bytes = micRecordWindow(MIC_SAMPLE_RATE, 1000, window, MIC_WINDOW_BYTES, nullptr);
    if (bytes == 0) {
        Serial.println("MIC_TEST_ERROR capture_failed");
        return false;
    }
    const int16_t* samples = (const int16_t*)window;
    const size_t count = bytes / sizeof(int16_t);
    int32_t peak = 0;
    int64_t sum = 0;
    double sumSq = 0.0;
    for (size_t i = 0; i < count; i++) {
        const int32_t v = samples[i];
        if (abs(v) > peak) peak = abs(v);
        sum += v;
        sumSq += (double)v * (double)v;
    }
    const int32_t rms = (int32_t)lround(sqrt(sumSq / (double)count));
    const int32_t dc = (int32_t)(sum / (int64_t)count);
    Serial.printf("MIC_TEST_DONE ok=1 samples=%u peak=%ld rms=%ld dc=%ld\n",
                  (unsigned)count, (long)peak, (long)rms, (long)dc);
    return true;
}
