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
#include "cloud_client.h"
#include "display.h"
#include "galaxy.h"
#include "mic_input.h"
#include "radar_ui.h"
#include "record_button_gesture.h"
#include "result_ui.h"
#include "ui.h"
#include "wifi_portal.h"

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
RecordButtonGesture s_recordButton;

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
        uiStatus = "暫無該鳥合成音";
    }
    else if (result.cacheStatus == 4 || status == CACHE_SD_ERROR) uiStatus = "TF 讀寫失敗 已降級";
    else if (result.cacheStatus == 3) uiStatus = "資料獲取失敗 已降級";
    else if (status != CACHE_HIT) uiStatus = "資料降級";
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

char s_cloudError[64] = {0};
LinkResult s_cloudResult;
CacheEntry s_cloudEntry;
CacheEntry s_displayEntry;
CacheEntry s_cachedEntry;

void acceptCloudResult(const LinkResult& result, const CacheEntry& cloudEntry) {
    if (result.confidence > s_bestConfidence) s_bestConfidence = result.confidence;
    s_displayEntry = cloudEntry;
    if (cacheLookup(result.scientificName, result.mapVersion, s_cachedEntry) == CACHE_HIT) {
        s_displayEntry = s_cachedEntry;
    }
    s_displayEntry.speciesIndex = result.speciesIndex;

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

    const char* uiStatus = nullptr;
    if (!playable) {
        uiStatus = "暫無該鳥合成音";
    } else if (!s_displayEntry.hasSticker) {
        uiStatus = "雲端識別（無貼紙）";
    }
    setState(RESULT);
    resultUiDraw(s_displayEntry, result.confidence, uiStatus);
}

void captureAndUpload() {
    uint8_t* window = micWindowBuffer();
    if (!window) {
        s_errorDetail = "錄音快取分配失敗";
        setState(SAFE_SILENCE);
        return;
    }

    s_recordStarted = millis();
    setState(RECORDING);
    linkLog("app: onboard ES8311 record begin");
    const size_t bytes = micRecordWindow(
        MIC_SAMPLE_RATE, MIC_WINDOW_MS, window, MIC_WINDOW_BYTES, serviceRadar);
    if (bytes != MIC_WINDOW_BYTES) {
        linkLog("app: onboard ES8311 record failed");
        s_errorDetail = "咪高峰錄音失敗";
        setState(SAFE_SILENCE);
        return;
    }

    s_inferStarted = millis();
    setState(UPLOADING);
    linkLog("app: onboard ES8311 record end");

    if (wifiServerUrlConfigured()) {
        // Release I2S TX DMA buffers during the HTTPS TLS handshake so mbedTLS
        // has maximum internal DRAM headroom; acceptCloudResult restores playback.
        audioEnterSafeSilence();
        setState(INFERRING);
        s_cloudError[0] = '\0';
        if (cloudRecognizePcm(window, bytes, s_cloudResult, s_cloudEntry,
                              s_cloudError, sizeof(s_cloudError))) {
            acceptCloudResult(s_cloudResult, s_cloudEntry);
        } else {
            s_errorDetail = s_cloudError[0] ? s_cloudError : "雲端識別失敗";
            setState(SAFE_SILENCE);
            audioEnterSafeSilence();
        }
        return;
    }

    if (!linkSendPcm(window, bytes, serviceRadar)) {
        s_errorDetail = "未連接識別主機";
        setState(SAFE_SILENCE);
        audioEnterSafeSilence();
        return;
    }

    s_inferStarted = millis();
    setState(INFERRING);
}

void startAttempt() {
    if (s_state == UPLOADING || s_state == INFERRING) linkAbort();
    s_resultHasSynthesis = false;
    s_window = 1;
    s_bestConfidence = 0.0f;
    s_errorDetail = nullptr;
    captureAndUpload();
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
    if (!wifiConfigHasSsid()) {
        s_state = RADAR_IDLE;
        wifiPortalStart();
    } else {
        setState(RADAR_IDLE);
    }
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
    startAttempt();
}

void appBirdnetLoop() {
    if (wifiPortalIsActive()) {
        s_recordButton.reset();
        buttonsUpdate();
        const bool saved = wifiPortalLoop();
        const bool skipped = btnWasPressed(BTN_BOOT) || btnWasPressed(BTN_TOUCH);
        if (saved || skipped) {
            if (skipped) wifiPortalStop(true);
            radarUiReset();
            setState(RADAR_IDLE);
        }
        delay(2);
        return;
    }

    chorusTick();
    linkService();
    buttonsUpdate();
    const uint32_t now = millis();
    const bool bootPressed = btnWasPressed(BTN_BOOT);
    const RecordButtonGesture::Action action = bootPressed
        ? s_recordButton.press(now) : s_recordButton.poll(now);
    if (action == RecordButtonGesture::WIFI_SETUP) {
        if (s_state == UPLOADING || s_state == INFERRING) linkAbort();
        chorusSetEnabled(false);
        audioSetRunning(false);
        audioEnterSafeSilence();
        galaxySetSpecies(-1);
        s_resultHasSynthesis = false;
        s_window = 0;
        s_bestConfidence = 0.0f;
        s_errorDetail = nullptr;
        s_state = RADAR_IDLE;
        wifiPortalStart();
        return;
    }
    if (action == RecordButtonGesture::RECORD) {
        Serial.printf("app: boot click, state=%d\n", (int)s_state);
        appBirdnetButton();
    }
    if (btnWasPressed(BTN_TOUCH)) {
        s_recordButton.reset();
        Serial.printf("app: touch press, state=%d\n", (int)s_state);
        if (s_state == RESULT && s_resultHasSynthesis) {
            chorusSetMode(chorusMode() == MODE_SOLO ? MODE_CHORUS : MODE_SOLO);
            Serial.printf("app: mode %s\n", chorusMode() == MODE_SOLO ? "solo" : "chorus");
        } else {
            appBirdnetButton();
        }
    }

    if (s_state == INFERRING) {
        LinkResult result;
        if (linkTakeResult(result)) {
            acceptResult(result);
        } else if (millis() - s_inferStarted >= 120000) {
            s_errorDetail = "宿主斷開或識別逾時";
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
