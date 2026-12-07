#include "sd_tools.h"

#include <Arduino.h>
#include <SdFat.h>
#include <SPI.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_chip_info.h>

#include "bird_cache.h"
#include "board_config.h"
#include "chinese_text.h"
#include "wifi_portal.h"

extern SdFs s_sdfat;

namespace {
uint8_t s_formatSectorBuf[512];

void printPinIdleLevels() {
    pinMode(board::SD_CS, INPUT_PULLUP);
    pinMode(board::SD_SCK, INPUT_PULLUP);
    pinMode(board::SD_MOSI, INPUT_PULLUP);
    pinMode(board::SD_MISO, INPUT_PULLUP);
    delay(5);
    Serial.printf("sd: idle pullup levels cs(%d)=%d sck(%d)=%d mosi(%d)=%d miso(%d)=%d\n",
                  (int)board::SD_CS, digitalRead(board::SD_CS),
                  (int)board::SD_SCK, digitalRead(board::SD_SCK),
                  (int)board::SD_MOSI, digitalRead(board::SD_MOSI),
                  (int)board::SD_MISO, digitalRead(board::SD_MISO));
}

bool rawCardBegin(uint8_t& outErrCode, uint8_t& outErrData) {
    struct Attempt {
        uint32_t hz;
        uint8_t mode;
        const char* label;
    };
    const Attempt attempts[] = {
        {SD_SCK_MHZ(4), DEDICATED_SPI, "4MHz-dedicated"},
        {SD_SCK_MHZ(1), SHARED_SPI, "1MHz-shared"},
        {400000UL, SHARED_SPI, "400kHz-shared"},
    };
    outErrCode = 0;
    outErrData = 0;

    for (const Attempt& attempt : attempts) {
        s_sdfat.end();
        SPI.end();
        pinMode(board::SD_CS, OUTPUT);
        digitalWrite(board::SD_CS, HIGH);
        SPI.begin(board::SD_SCK, board::SD_MISO, board::SD_MOSI, -1);
        gpio_pullup_en((gpio_num_t)board::SD_MISO);
        gpio_pullup_en((gpio_num_t)board::SD_MOSI);
        delay(20);
        SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
        for (int i = 0; i < 10; i++) SPI.transfer(0xFF);
        SPI.endTransaction();

        const SdSpiConfig config(board::SD_CS, USER_SPI_BEGIN | attempt.mode, attempt.hz, &SPI);
        if (s_sdfat.cardBegin(config)) {
            Serial.printf("sd: format raw cardBegin OK via %s\n", attempt.label);
            return true;
        }
        outErrCode = s_sdfat.card() ? s_sdfat.card()->errorCode() : 0xFF;
        outErrData = s_sdfat.card() ? s_sdfat.card()->errorData() : 0xFF;
        Serial.printf("sd: format cardBegin %s fail code=%02X data=%02X\n",
                      attempt.label, outErrCode, outErrData);
    }
    return false;
}
}  // namespace

void sdToolsPrintInfo() {
    Serial.println("INFO_BEGIN");
    Serial.printf("info: board=spotpear-muma-1-54 build=%s %s\n", __DATE__, __TIME__);
    Serial.printf("info: chip=%s rev=%d flash=%luMB psram=%luMB freeHeap=%lu\n",
                  ESP.getChipModel(),
                  ESP.getChipRevision(),
                  (unsigned long)(ESP.getFlashChipSize() / (1024UL * 1024UL)),
                  (unsigned long)(ESP.getPsramSize() / (1024UL * 1024UL)),
                  (unsigned long)ESP.getFreeHeap());
    Serial.printf("info: sd_pins sck=%d mosi=%d miso=%d cs=%d mounted=%d\n",
                  (int)board::SD_SCK, (int)board::SD_MOSI, (int)board::SD_MISO,
                  (int)board::SD_CS, sdCardMounted() ? 1 : 0);
    char ssid[36] = {0};
    char pass[68] = {0};
    const bool hasSsid = wifiConfigLoad(ssid, sizeof(ssid), pass, sizeof(pass));
    Serial.printf("info: wifi configured=%d ssid=%s status=%d ip=%s portal=%d\n",
                  hasSsid ? 1 : 0,
                  hasSsid ? ssid : "",
                  (int)WiFi.status(),
                  WiFi.isConnected() ? WiFi.localIP().toString().c_str() : "0.0.0.0",
                  wifiPortalIsActive() ? 1 : 0);
    char serverUrl[164] = {0};
    const bool hasServer = wifiServerUrlLoad(serverUrl, sizeof(serverUrl));
    Serial.printf("info: cloud configured=%d url=%s\n", hasServer ? 1 : 0, hasServer ? serverUrl : "");
    const char* lastLog = sdCardLastLog();
    if (lastLog && lastLog[0]) {
        Serial.println("info: last_sd_log_begin");
        Serial.print(lastLog);
        Serial.println("info: last_sd_log_end");
    }
    Serial.println("INFO_END");
}

bool sdToolsDiagnose() {
    Serial.println("SD_DIAG_BEGIN");
    sdLock();
    s_sdfat.end();
    SPI.end();
    sdCardSetMounted(false);
    printPinIdleLevels();
    sdUnlock();

    const bool mounted = sdCardMount();
    if (mounted) {
        sdLock();
        const bool hasFont = s_sdfat.exists("/NotoSansSC.ttf");
        const bool hasBirds = s_sdfat.exists("/birds");
        int rootEntries = 0;
        FsFile root = s_sdfat.open("/");
        if (root) {
            FsFile entry;
            while (entry.openNext(&root, O_RDONLY)) {
                rootEntries++;
                entry.close();
                if (rootEntries >= 50) break;
            }
            root.close();
        }
        sdUnlock();
        Serial.printf("sd: diag mounted=1 rootEntries=%d hasFont=%d hasBirds=%d\n",
                      rootEntries, hasFont ? 1 : 0, hasBirds ? 1 : 0);
        Serial.println("SD_DIAG_END ok=1");
        return true;
    }

    Serial.println("sd: SPI mount failed; running read-only 1-bit SD_MMC probe...");
    sdLock();
    s_sdfat.end();
    SPI.end();
    uint64_t mmcSize = 0;
    uint8_t mmcType = 0;
    const bool mmcOk = sdToolsProbeSdmmc1Bit(mmcSize, mmcType);
    sdUnlock();
    if (mmcOk) {
        Serial.printf("sd: sdmmc 1-bit probe OK type=%u size=%luMB (card responds in SDMMC mode, not SPI)\n",
                      (unsigned)mmcType, (unsigned long)(mmcSize / (1024ULL * 1024ULL)));
    } else {
        Serial.println("sd: sdmmc 1-bit probe FAILED (no card response in SDMMC mode either)");
    }
    Serial.println("SD_DIAG_END ok=0");
    return false;
}

bool sdToolsFormat() {
    Serial.println("SD_FORMAT_BEGIN");
    sdLock();
    sdCardSetMounted(false);

    uint8_t errCode = 0;
    uint8_t errData = 0;
    if (!rawCardBegin(errCode, errData)) {
        s_sdfat.end();
        sdUnlock();
        Serial.printf("SD_FORMAT_ERROR card_init code=%02X data=%02X\n", errCode, errData);
        return false;
    }

    const uint32_t sectors = s_sdfat.card()->sectorCount();
    const uint32_t mb = (uint32_t)(((uint64_t)sectors * 512ULL) / (1024ULL * 1024ULL));
    const char* targetFs = sectors <= 67108864UL ? "FAT32" : "exFAT";
    Serial.printf("sd: formatting card type=%u sectors=%lu size=%luMB target=%s\n",
                  (unsigned)s_sdfat.card()->type(), (unsigned long)sectors,
                  (unsigned long)mb, targetFs);

    FsFormatter formatter;
    const bool formatted = formatter.format(s_sdfat.card(), s_formatSectorBuf, &Serial);
    if (!formatted) {
        const uint8_t fCode = s_sdfat.card()->errorCode();
        const uint8_t fData = s_sdfat.card()->errorData();
        s_sdfat.end();
        sdUnlock();
        Serial.printf("SD_FORMAT_ERROR format_failed code=%02X data=%02X\n", fCode, fData);
        return false;
    }

    s_sdfat.end();
    sdUnlock();
    Serial.println("sd: format finished; verifying mount...");

    if (!sdCardMount()) {
        Serial.println("SD_FORMAT_ERROR remount_failed");
        return false;
    }
    Serial.println("SD_FORMAT_DONE ok=1");
    return true;
}
