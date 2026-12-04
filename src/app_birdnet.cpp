#include "app_birdnet.h"

#include <Arduino.h>
#include <stdio.h>

#include "audio.h"
#include "bird_cache.h"
#include "bird_data.h"
#include "birdnet_link.h"
#include "board_config.h"
#include "buttons.h"
#include "chorus.h"
#include "display.h"
#include "galaxy.h"
#include "radar_ui.h"
#include "result_ui.h"
#include "ui.h"

namespace {
AppBirdnetState s_state = RADAR_IDLE;
uint32_t s_inferStarted = 0;
uint32_t s_recordStarted = 0;
uint32_t s_lastFrame = 0;
uint32_t s_radarFrame = 0;
float s_bestConfidence = 0.0f;
uint8_t s_window = 0;
const char* s_errorDetail = nullptr;
bool s_resultHasSynthesis = false;

void finishManualRecording();

RadarPhase radarPhase(AppBirdnetState state) {
    switch (state) {
        case RECORDING: return RadarPhase::REC;
        case UPLOADING: return RadarPhase::TX;
        case INFERRING: return RadarPhase::AI;
        default: return RadarPhase::STBY;
    }
}

void drawRadar() {
    RadarState state{radarPhase(s_state), s_window, 5, s_bestConfidence, s_radarFrame, s_errorDetail};
    radarUiDraw(state);
}

void serviceRadar() {
    if (s_state == RESULT || millis() - s_lastFrame < 100) return;
    s_lastFrame = millis();
    s_radarFrame++;
    drawRadar();
}

void setState(AppBirdnetState state) {
    Serial.printf("app: state %d -> %d\n", (int)s_state, (int)state);
    s_state = state;
    if (state != RESULT) drawRadar();
}

void drawResult(const LinkResult& result) {
    CacheEntry entry;
    const CacheStatus status = cacheLookup(result.scientificName, result.mapVersion, entry);
    if (status != CACHE_HIT) {
        snprintf(entry.zh, sizeof(entry.zh), "%s", result.englishName);
        snprintf(entry.en, sizeof(entry.en), "%s", result.englishName);
        snprintf(entry.scientific, sizeof(entry.scientific), "%s", result.scientificName);
    }
    entry.speciesIndex = result.speciesIndex;
    const char* uiStatus = nullptr;
    if (result.speciesIndex < 0 || result.speciesIndex >= SPECIES_COUNT) {
        uiStatus = "暂无该鸟合成音";
    }
    else if (result.cacheStatus == 4 || status == CACHE_SD_ERROR) uiStatus = "TF 读写失败 已降级";
    else if (result.cacheStatus == 3) uiStatus = "资料获取失败 已降级";
    else if (status != CACHE_HIT) uiStatus = "资料降级";
    resultUiDraw(entry, result.confidence, uiStatus);
}

void acceptResult(const LinkResult& result) {
    if (result.confidence > s_bestConfidence) s_bestConfidence = result.confidence;
    CacheEntry cacheEntry;
    const CacheStatus status = cacheLookup(result.scientificName, result.mapVersion, cacheEntry);
    if (status != CACHE_HIT) {
        radarUiReset();
        setState(RADAR_IDLE);
        return;
    }
    const bool playable = result.speciesIndex >= 0 && result.speciesIndex < SPECIES_COUNT;
    s_resultHasSynthesis = playable;
    if (playable) {
        chorusSetSlot(result.speciesIndex + 1);
        chorusSetMode(MODE_CHORUS);
        galaxySetSpecies(result.speciesIndex);
        audioRestorePlayback();
        audioSetVolume(BIRDNET_RESULT_VOLUME);
        chorusSetEnabled(true);
        audioSetRunning(true);
    } else {
        audioEnterSafeSilence();
        galaxySetSpecies(-1);
    }
    char message[96];
    snprintf(message, sizeof(message), "app: %s index=%ld confidence=%.3f",
             playable ? "solo started" : "playback rejected",
             (long)result.speciesIndex, result.confidence);
    linkLog(message);
    setState(RESULT);
    drawResult(result);
}

void beginManualRecording() {
    s_recordStarted = millis();
    setState(RECORDING);
    linkLog("app: manual record begin");
}

void finishManualRecording() {
    if (millis() - s_recordStarted < 3000) {
        linkLog("app: manual record cancel");
        s_errorDetail = "录音至少3秒";
        setState(SAFE_SILENCE);
        return;
    }
    s_inferStarted = millis();
    setState(UPLOADING);
    linkLog("app: manual record end");
}

void startAttempt() {
    if (s_state == UPLOADING || s_state == INFERRING) linkAbort();
    s_resultHasSynthesis = false;
    s_window = 1;
    s_bestConfidence = 0.0f;
    s_errorDetail = nullptr;
    beginManualRecording();
}
}

void appBirdnetSetup() {
    chorusSetEnabled(false);
    audioSetRunning(false);
    audioSetVolume(BIRDNET_RESULT_VOLUME);
    audioEnterSafeSilence();
    linkInit();
    pinMode(board::PIN_BOOT, INPUT_PULLUP);
    Serial.printf("app: boot GPIO%d initial level=%d\n", board::PIN_BOOT, digitalRead(board::PIN_BOOT));
    setState(RADAR_IDLE);
}

void appBirdnetButton() {
    if (s_state == RESULT) {
        chorusSetEnabled(false);
        audioSetRunning(false);
        audioEnterSafeSilence();
        galaxySetSpecies(-1);
        s_window = 0;
        s_bestConfidence = 0.0f;
        s_errorDetail = nullptr;
        radarUiReset();
        setState(RADAR_IDLE);
        return;
    }
    if (s_state == RECORDING) {
        finishManualRecording();
        return;
    }
    startAttempt();
}

void appBirdnetLoop() {
    chorusTick();
    linkService();
    buttonsUpdate();
    // BOOT is the record key. Touch is the second key: on a result it switches
    // chorus and solo, and everywhere else it does the same record click.
    if (btnWasPressed(BTN_BOOT)) {
        Serial.printf("app: boot press, state=%d\n", (int)s_state);
        appBirdnetButton();
    }
    if (btnWasPressed(BTN_TOUCH)) {
        Serial.printf("app: touch press, state=%d\n", (int)s_state);
        if (s_state == RESULT && s_resultHasSynthesis) {
            chorusSetMode(chorusMode() == MODE_SOLO ? MODE_CHORUS : MODE_SOLO);
            Serial.printf("app: mode %s\n", chorusMode() == MODE_SOLO ? "solo" : "chorus");
        } else {
            appBirdnetButton();
        }
    }

    if (s_state == RECORDING && millis() - s_recordStarted >= 30000) {
        finishManualRecording();
    }
    if (s_state == UPLOADING && millis() - s_inferStarted >= 250) {
        s_inferStarted = millis();
        setState(INFERRING);
    }
    if (s_state == INFERRING) {
        LinkResult result;
        if (linkTakeResult(result)) {
            acceptResult(result);
        } else if (millis() - s_inferStarted >= 120000) {
            s_errorDetail = "宿主断开或识别超时";
            setState(SAFE_SILENCE);
            audioEnterSafeSilence();
        }
        linkPoll();
    }
    if (s_state == RESULT && s_resultHasSynthesis && millis() - s_lastFrame >= 40) {
        s_lastFrame = millis();
        galaxyFrame();
    } else if (s_state != RESULT) {
        serviceRadar();
    }
    delay(2);
}
