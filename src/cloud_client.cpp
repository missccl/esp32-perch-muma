#include "cloud_client.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "chinese_text.h"
#include "wifi_portal.h"

namespace {
uint8_t s_stickerBuf[4096];
char s_metaBuf[1024];
CacheEntry s_existingEntry;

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

bool beginHttp(HTTPClient& http, NetworkClient& plainClient,
               NetworkClientSecure& tlsClient, const String& url) {
    http.setConnectTimeout(15000);
    http.setTimeout(45000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (url.startsWith("https://")) {
        tlsClient.setInsecure();
        return http.begin(tlsClient, url);
    }
    return http.begin(plainClient, url);
}

void setErr(char* errBuf, size_t errCap, const char* msg) {
    if (errBuf && errCap) snprintf(errBuf, errCap, "%s", msg);
}

bool makeSafeName(const char* scientific, char* out, size_t cap) {
    if (!scientific || !out || cap < 2) return false;
    size_t len = 0;
    bool sep = false;
    for (const uint8_t* p = (const uint8_t*)scientific; *p && len + 1 < cap; p++) {
        const uint8_t c = *p;
        if (isalnum(c) || c == '_' || c == '.' || c == '-') {
            out[len++] = (char)c;
            sep = false;
        } else if (!sep) {
            out[len++] = '_';
            sep = true;
        }
    }
    out[len] = '\0';
    return len > 0 && isalpha((unsigned char)out[0]);
}

bool downloadAndCacheSticker(const String& baseUrl, const String& stickerPath,
                             const LinkResult& result, const CacheEntry& entry,
                             const char* stickerCrcHex) {
    if (!sdCardMounted()) {
        Serial.println("cloud: sticker skip (TF card not mounted)");
        return false;
    }
    if (!stickerPath.length() || !result.scientificName[0]) return false;

    char safeName[48];
    if (!makeSafeName(result.scientificName, safeName, sizeof(safeName))) {
        Serial.printf("cloud: sticker skip (invalid name '%s')\n", result.scientificName);
        return false;
    }

    uint32_t expectedCrc = 0;
    if (!stickerCrcHex || sscanf(stickerCrcHex, "%8lx", &expectedCrc) != 1) {
        Serial.printf("cloud: sticker skip (bad crc '%s')\n", stickerCrcHex ? stickerCrcHex : "");
        return false;
    }

    const String url = baseUrl + stickerPath;
    Serial.printf("cloud: GET sticker %s -> /birds/%s\n", url.c_str(), safeName);
    size_t written = 0;
    {
        NetworkClient plainClient;
        NetworkClientSecure tlsClient;
        HTTPClient http;
        if (!beginHttp(http, plainClient, tlsClient, url)) {
            Serial.println("cloud: sticker http.begin failed");
            return false;
        }

        const int code = http.GET();
        if (code != 200) {
            Serial.printf("cloud: sticker HTTP %d\n", code);
            http.end();
            return false;
        }

        const int contentLen = http.getSize();
        if (contentLen > 0 && (size_t)contentLen != CACHE_STICKER_BYTES) {
            Serial.printf("cloud: sticker unexpected size %d\n", contentLen);
            http.end();
            return false;
        }

        if (!cacheWriterBegin(CACHE_FILE_STICKER, safeName,
                              CACHE_STICKER_BYTES, expectedCrc)) {
            Serial.printf("cloud: cacheWriterBegin(sticker, %s) failed\n", safeName);
            http.end();
            return false;
        }

        WiFiClient* stream = http.getStreamPtr();
        const uint32_t startedAt = millis();
        const uint32_t deadline = startedAt + 30000;
        while (written < CACHE_STICKER_BYTES && (int32_t)(millis() - deadline) < 0) {
            const int avail = stream->available();
            if (avail < 0) break;
            if (avail == 0) {
                if (!http.connected()) break;
                delay(5);
                continue;
            }
            const size_t toRead = (size_t)avail > sizeof(s_stickerBuf)
                ? sizeof(s_stickerBuf) : (size_t)avail;
            const size_t capped = (written + toRead > CACHE_STICKER_BYTES)
                ? (CACHE_STICKER_BYTES - written) : toRead;
            // Use bulk Client::read(buf, len) — Stream::readBytes() reads 1 byte
            // at a time through mbedTLS (~350 B/s) and times out on 100 KB stickers.
            const int n = stream->read(s_stickerBuf, capped);
            if (n < 0) break;
            if (n == 0) {
                delay(5);
                continue;
            }
            if (!cacheWriterWrite(s_stickerBuf, (size_t)n)) {
                Serial.println("cloud: cacheWriterWrite(sticker) failed");
                cacheWriterAbort();
                http.end();
                return false;
            }
            written += (size_t)n;
        }
        Serial.printf("cloud: sticker stream done written=%u/%u in %lu ms\n",
                      (unsigned)written, (unsigned)CACHE_STICKER_BYTES,
                      (unsigned long)(millis() - startedAt));
        http.end();
    }

    if (written != CACHE_STICKER_BYTES || !cacheWriterFinish()) {
        Serial.printf("cloud: sticker finish failed written=%u expected=%u\n",
                      (unsigned)written, (unsigned)CACHE_STICKER_BYTES);
        cacheWriterAbort();
        return false;
    }

    const bool missingAuth = !entry.authority[0] ||
                             !strcmp(entry.authority, "暫無資料") ||
                             !strcmp(entry.authority, "暂无资料");
    const char* safeAuthority = missingAuth ? "unknown" : entry.authority;

    const int metaLen = snprintf(
        s_metaBuf, sizeof(s_metaBuf),
        "formatVersion=1\n"
        "mapVersion=%s\n"
        "speciesIndex=%ld\n"
        "stickerCrc=%s\n"
        "scientific=%s\n"
        "matchScientific=%s\n"
        "zh=%s\n"
        "en=%s\n"
        "authority=%s\n"
        "length=暫無資料\n"
        "mass=暫無資料\n"
        "months=暫無資料\n"
        "places=暫無資料\n"
        "recordCutoff=暫無資料\n"
        "recordBasis=雲端 BirdNET v2.4\n"
        "stickerCredit=花叔鳥類貼紙\n"
        "dataCredit=BirdNET v2.4\n"
        "sourceCredit=Perch Cloud\n",
        result.mapVersion,
        (long)result.speciesIndex,
        stickerCrcHex,
        entry.scientific,
        result.scientificName,
        entry.zh,
        entry.en,
        safeAuthority);
    if (metaLen <= 0 || (size_t)metaLen >= sizeof(s_metaBuf)) return false;

    const uint32_t metaCrc = crc32Update(0, (const uint8_t*)s_metaBuf, (size_t)metaLen);
    if (!cacheWriterBegin(CACHE_FILE_META, safeName, (uint32_t)metaLen, metaCrc)) {
        Serial.printf("cloud: cacheWriterBegin(meta, %s) failed\n", safeName);
        return false;
    }
    if (!cacheWriterWrite((const uint8_t*)s_metaBuf, (size_t)metaLen) || !cacheWriterFinish()) {
        Serial.println("cloud: cacheWriterFinish(meta) failed");
        cacheWriterAbort();
        return false;
    }
    Serial.printf("cloud: cached sticker+meta for %s (%s) on TF\n",
                  result.scientificName, safeName);
    return true;
}
}  // namespace

bool cloudRecognizePcm(const uint8_t* pcm, size_t pcmBytes,
                       LinkResult& outResult, CacheEntry& outEntry,
                       char* errBuf, size_t errCap) {
    outResult = LinkResult{};
    memset(&outEntry, 0, sizeof(outEntry));
    outEntry.speciesIndex = -1;

    if (!pcm || pcmBytes == 0) {
        setErr(errBuf, errCap, "錄音資料為空");
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) {
        Serial.printf("cloud: WiFi not connected (status=%d)\n", (int)WiFi.status());
        setErr(errBuf, errCap, "Wi-Fi 未連接");
        return false;
    }

    char baseUrlBuf[164] = {0};
    if (!wifiServerUrlLoad(baseUrlBuf, sizeof(baseUrlBuf))) {
        setErr(errBuf, errCap, "未設定雲端伺服器");
        return false;
    }

    const String baseUrl(baseUrlBuf);
    const String url = baseUrl + "/api/recognize";
    Serial.printf("cloud: POST %s (%u bytes) heap=%u internal=%u stackFree=%u\n",
                  url.c_str(), (unsigned)pcmBytes,
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr));

    String body;
    {
        NetworkClient plainClient;
        NetworkClientSecure tlsClient;
        HTTPClient http;
        if (!beginHttp(http, plainClient, tlsClient, url)) {
            setErr(errBuf, errCap, "雲端連線初始化失敗");
            return false;
        }
        http.addHeader("Content-Type", "application/octet-stream");
        const int code = http.POST((uint8_t*)pcm, pcmBytes);
        if (code != 200) {
            Serial.printf("cloud: recognize HTTP error %d (%s)\n",
                          code, http.errorToString(code).c_str());
            http.end();
            setErr(errBuf, errCap, code <= 0 ? "雲端網絡逾時" : "雲端識別返回錯誤");
            return false;
        }
        body = http.getString();
        http.end();
    }
    Serial.printf("cloud: response len=%u internal=%u stackFree=%u\n",
                  (unsigned)body.length(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr));

    bool okFlag = false;
    bool hasSticker = false;
    String stickerPath;
    char stickerCrc[16] = {0};

    int start = 0;
    while (start < (int)body.length()) {
        int end = body.indexOf('\n', start);
        if (end < 0) end = body.length();
        String line = body.substring(start, end);
        line.trim();
        start = end + 1;
        const int eq = line.indexOf('=');
        if (eq <= 0) continue;
        const String key = line.substring(0, eq);
        const String val = line.substring(eq + 1);
        if (key == "ok") okFlag = (val == "1");
        else if (key == "scientific") {
            snprintf(outResult.scientificName, sizeof(outResult.scientificName), "%s", val.c_str());
            snprintf(outEntry.scientific, sizeof(outEntry.scientific), "%s", val.c_str());
            snprintf(outEntry.matchScientific, sizeof(outEntry.matchScientific), "%s", val.c_str());
        } else if (key == "en") {
            snprintf(outResult.englishName, sizeof(outResult.englishName), "%s", val.c_str());
            snprintf(outEntry.en, sizeof(outEntry.en), "%s", val.c_str());
        } else if (key == "zh") {
            snprintf(outEntry.zh, sizeof(outEntry.zh), "%s", val.c_str());
        } else if (key == "authority") {
            snprintf(outEntry.authority, sizeof(outEntry.authority), "%s", val.c_str());
        } else if (key == "confidence") {
            outResult.confidence = strtof(val.c_str(), nullptr);
        } else if (key == "speciesIndex") {
            outResult.speciesIndex = (int32_t)strtol(val.c_str(), nullptr, 10);
            outEntry.speciesIndex = outResult.speciesIndex;
        } else if (key == "mapVersion") {
            snprintf(outResult.mapVersion, sizeof(outResult.mapVersion), "%s", val.c_str());
            snprintf(outEntry.mapVersion, sizeof(outEntry.mapVersion), "%s", val.c_str());
        } else if (key == "hasSticker") {
            hasSticker = (val == "1");
        } else if (key == "stickerPath") {
            stickerPath = val;
        } else if (key == "stickerCrc") {
            snprintf(stickerCrc, sizeof(stickerCrc), "%s", val.c_str());
            snprintf(outEntry.stickerCrc, sizeof(outEntry.stickerCrc), "%s", val.c_str());
        }
    }

    if (!okFlag || !outResult.scientificName[0]) {
        Serial.printf("cloud: invalid response body: %s\n", body.c_str());
        setErr(errBuf, errCap, "雲端返回格式異常");
        return false;
    }
    if (!outEntry.zh[0]) {
        snprintf(outEntry.zh, sizeof(outEntry.zh), "%s",
                 outEntry.en[0] ? outEntry.en : outResult.scientificName);
    }

    outResult.cacheStatus = 1;
    if (sdCardMounted()) {
        if (cacheLookup(outResult.scientificName, outResult.mapVersion, s_existingEntry) == CACHE_HIT) {
            outEntry = s_existingEntry;
            outResult.cacheStatus = 0;
        } else if (hasSticker && stickerPath.length()) {
            if (downloadAndCacheSticker(baseUrl, stickerPath, outResult, outEntry, stickerCrc)) {
                outEntry.hasSticker = true;
                outResult.cacheStatus = 0;
            }
        }
    }

    Serial.printf("cloud: recognized %s (%s) conf=%.3f species=%ld\n",
                  outResult.scientificName, outEntry.zh, outResult.confidence,
                  (long)outResult.speciesIndex);
    return true;
}

bool cloudTestHealth() {
    Serial.println("CLOUD_TEST_BEGIN");
    if (WiFi.status() != WL_CONNECTED) {
        Serial.printf("CLOUD_TEST_ERROR wifi_not_connected status=%d\n", (int)WiFi.status());
        return false;
    }
    char baseUrlBuf[164] = {0};
    if (!wifiServerUrlLoad(baseUrlBuf, sizeof(baseUrlBuf))) {
        Serial.println("CLOUD_TEST_ERROR server_not_configured");
        return false;
    }
    const String url = String(baseUrlBuf) + "/health";
    Serial.printf("cloud: GET %s\n", url.c_str());

    NetworkClient plainClient;
    NetworkClientSecure tlsClient;
    HTTPClient http;
    if (!beginHttp(http, plainClient, tlsClient, url)) {
        Serial.println("CLOUD_TEST_ERROR http_begin_failed");
        return false;
    }
    const int code = http.GET();
    if (code != 200) {
        Serial.printf("CLOUD_TEST_ERROR http=%d msg=%s\n", code, http.errorToString(code).c_str());
        http.end();
        return false;
    }
    const String body = http.getString();
    http.end();
    Serial.printf("CLOUD_TEST_OK code=200 body=%s\n", body.c_str());
    return true;
}
