#include "font_receiver.h"

#include <Arduino.h>
#include <SdFat.h>
#include <SPI.h>
#include <ctype.h>
#include <string.h>

#include "board_config.h"
#include "chinese_text.h"
#include "cloud_client.h"
#include "display.h"
#include "mic_input.h"
#include "radar_ui.h"
#include "sd_tools.h"
#include "wifi_portal.h"

SdFs s_sdfat;

namespace {
uint8_t s_chunk[2048];

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t length) {
    crc = ~crc;
    while (length--) {
        crc ^= *data++;
        for (uint8_t bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320 & (-(int32_t)(crc & 1)));
        }
    }
    return ~crc;
}

String readLine() {
    String line = Serial.readStringUntil('\n');
    line.trim();
    return line;
}

void removePartial(const char* name) {
    String path = String("/") + name + ".part";
    if (s_sdfat.exists(path.c_str())) s_sdfat.remove(path.c_str());
}

bool fail(FsFile& file, const char* name, const String& reason) {
    file.close();
    removePartial(name);
    Serial.printf("FONT_ERROR %s\n", reason.c_str());
    return false;
}

bool allowedAsset(const char* name) {
    if (!name || strstr(name, "..") || name[0] == '/') return false;
    if (!strcmp(name, "NotoSansSC.ttf") || !strcmp(name, "OFL.txt")) return true;
    if (strncmp(name, "birds/", 6) != 0) return false;
    const char* slash = strchr(name + 6, '/');
    if (!slash || slash == name + 6) return false;
    if (strcmp(slash, "/sticker.rgb565") != 0 && strcmp(slash, "/meta.txt") != 0) return false;
    for (const char* p = name; *p; p++) {
        const unsigned char c = *p;
        if (!(isalnum(c) || c == '_' || c == '.' || c == '-' || c == '/')) return false;
    }
    return true;
}

void ensureParents(const char* name) {
    String full = String("/") + name;
    for (int slash = full.indexOf('/', 1); slash > 0; slash = full.indexOf('/', slash + 1)) {
        const String dir = full.substring(0, slash);
        if (!s_sdfat.exists(dir.c_str())) s_sdfat.mkdir(dir.c_str());
    }
}

bool receiveFile(const char* name, uint32_t expectedSize, uint32_t expectedCrc) {
    if (!allowedAsset(name)) {
        Serial.println("FONT_ERROR unsupported filename");
        return false;
    }
    if (expectedSize == 0 || expectedSize > 64UL * 1024UL * 1024UL) {
        Serial.println("FONT_ERROR invalid size");
        return false;
    }

    ensureParents(name);
    String finalPath = String("/") + name;
    String partPath = finalPath + ".part";
    if (s_sdfat.exists(partPath.c_str())) s_sdfat.remove(partPath.c_str());
    FsFile file = s_sdfat.open(partPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
    if (!file) {
        Serial.printf("FONT_ERROR cannot open %s\n", partPath.c_str());
        return false;
    }

    Serial.printf("FONT_READY %s\n", name);
    uint32_t received = 0;
    uint32_t crc = 0;
    while (received < expectedSize) {
        const size_t wanted = expectedSize - received > sizeof(s_chunk)
            ? sizeof(s_chunk) : expectedSize - received;
        const size_t actual = Serial.readBytes(s_chunk, wanted);
        if (actual != wanted) {
            Serial.printf("FONT_DEBUG chunk wanted=%u actual=%u received=%lu\n",
                          (unsigned)wanted, (unsigned)actual, (unsigned long)received);
            return fail(file, name, "chunk timeout");
        }
        const String line = readLine();
        uint32_t expectedChunkCrc = 0;
        if (sscanf(line.c_str(), "%8lx", &expectedChunkCrc) != 1) {
            return fail(file, name, "missing chunk crc");
        }
        const uint32_t chunkCrc = crc32Update(0, s_chunk, actual);
        if (chunkCrc != expectedChunkCrc) {
            Serial.printf("FONT_RETRY %lu\n", (unsigned long)received);
            continue;
        }
        const size_t written = file.write(s_chunk, actual);
        if (written != actual) {
            return fail(file, name, "write failed");
        }
        received += actual;
        crc = crc32Update(crc, s_chunk, actual);
        Serial.printf("FONT_ACK %lu %08lX\n", (unsigned long)received, (unsigned long)crc);
    }

    if (readLine() != "FONT_END") return fail(file, name, "missing end marker");
    if (received != expectedSize || crc != expectedCrc) return fail(file, name, "file crc mismatch");
    file.close();
    if (s_sdfat.exists(finalPath.c_str())) s_sdfat.remove(finalPath.c_str());
    if (!s_sdfat.rename(partPath.c_str(), finalPath.c_str())) {
        s_sdfat.remove(partPath.c_str());
        Serial.println("FONT_ERROR rename failed");
        return false;
    }
    Serial.printf("FONT_DONE %s %08lX\n", name, (unsigned long)crc);
    return true;
}
}

void fontReceiverRun() {
    Serial.setRxBufferSize(4096);
    s_sdfat.end();
    if (!sdCardMount()) {
        Serial.println("FONT_ERROR SdFat init");
        return;
    }
    displayGfx().fillScreen(RGB565_BLACK);
    displayGfx().setTextSize(2);
    displayGfx().setTextColor(RGB565_WHITE, RGB565_BLACK);
    displayGfx().setCursor(8, 80);
    displayGfx().print("TF WRITE");
    Serial.println("FONT_RECEIVER_READY");
    Serial.setTimeout(8000);

    while (true) {
        char name[96] = {0};
        uint32_t size = 0;
        uint32_t crc = 0;
        const String line = readLine();
        if (line.length() == 0) continue;
        if (line == "ASSET_END") {
            Serial.println("ASSET_DONE");
            delay(200);
            esp_restart();
        }
        if (sscanf(line.c_str(), "FONT_BEGIN %95s %lu %8lx", name, &size, &crc) != 3) {
            Serial.println("FONT_ERROR invalid begin");
            continue;
        }
        receiveFile(name, size, crc);
    }
}

void fontReceiverPoll() {
    static String line;
    static uint32_t lastBeacon = 0;
    if (Serial && millis() - lastBeacon >= 2000) {
        lastBeacon = millis();
        Serial.println("PERCH_READY");
    }
    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c != '\n') {
            if (line.length() < 384) line += c;
            continue;
        }
        line.trim();
        if (line == "PERCH_ASSET") {
            line = "";
            fontReceiverRun();
        } else if (line == "PERCH_INFO") {
            line = "";
            sdToolsPrintInfo();
        } else if (line == "PERCH_SD_DIAG") {
            line = "";
            sdToolsDiagnose();
        } else if (line == "PERCH_SD_FORMAT") {
            line = "";
            sdToolsFormat();
        } else if (line == "PERCH_MIC_TEST") {
            line = "";
            micRunSelfTest();
        } else if (line == "PERCH_WIFI_GET") {
            line = "";
            wifiPortalPrintStatus();
            wifiPortalPrintServerUrl();
        } else if (line.startsWith("PERCH_WIFI_SET ")) {
            char hexSsid[80] = {0};
            char hexPass[144] = {0};
            const int parsed = sscanf(line.c_str() + 15, "%79s %143s", hexSsid, hexPass);
            line = "";
            const bool wasPortal = wifiPortalIsActive();
            if (parsed >= 1 && wifiPortalSetFromHex(hexSsid, parsed >= 2 ? hexPass : "-")) {
                if (wasPortal) radarUiReset();
            } else if (parsed < 1) {
                Serial.println("WIFI_SET_ERROR usage");
            }
        } else if (line == "PERCH_WIFI_CLEAR") {
            line = "";
            wifiConfigClear();
            wifiPortalStart();
            Serial.println("WIFI_CLEAR_OK");
        } else if (line == "PERCH_WIFI_PORTAL") {
            line = "";
            wifiPortalStart();
        } else if (line == "PERCH_SERVER_GET") {
            line = "";
            wifiPortalPrintServerUrl();
        } else if (line.startsWith("PERCH_SERVER_SET ")) {
            String hexUrl = line.substring(17);
            hexUrl.trim();
            line = "";
            wifiPortalSetServerFromHex(hexUrl.c_str());
        } else if (line == "PERCH_CLOUD_TEST") {
            line = "";
            cloudTestHealth();
        } else if (line == "PERCH_REBOOT") {
            line = "";
            Serial.println("PERCH_REBOOTING");
            Serial.flush();
            delay(100);
            esp_restart();
        }
        line = "";
    }
}
