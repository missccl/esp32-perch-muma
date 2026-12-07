#include "birdnet_link.h"

#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <stdlib.h>
#include <string.h>

#include "bird_cache.h"
#include "wifi_portal.h"

namespace {
constexpr uint8_t PROTOCOL_VERSION = 1;
constexpr uint8_t REC_START = 1;
constexpr uint8_t REC_DATA = 2;
constexpr uint8_t REC_END = 3;
constexpr uint8_t FILE_BEGIN = 4;
constexpr uint8_t FILE_DATA = 5;
constexpr uint8_t FILE_END = 6;
constexpr uint8_t CACHE_QUERY = 7;
constexpr uint8_t RESULT = 8;
constexpr uint8_t ACK = 9;
constexpr uint8_t NACK = 10;
constexpr uint8_t ABORT = 11;
constexpr uint8_t LOG = 12;
constexpr uint8_t ERROR_GENERIC = 1;
constexpr uint8_t ERROR_SEQUENCE = 2;
constexpr uint8_t ERROR_CRC = 3;
constexpr uint8_t ERROR_SD = 4;

struct Frame {
    uint8_t type = 0;
    uint16_t flags = 0;
    uint32_t transaction = 0;
    uint16_t sequence = 0;
    uint32_t payloadLength = 0;
    uint8_t payload[LINK_MAX_PAYLOAD];
};

Frame s_frame;
uint8_t s_header[20];
size_t s_lastReadReceived = 0;
uint32_t s_pcmTransaction = 0;
bool s_fileActive = false;
uint32_t s_fileTransaction = 0;
uint32_t s_fileSize = 0;
uint32_t s_fileCrc = 0;
uint16_t expectedSequence = 0;
uint32_t receivedBytes = 0;
bool s_resultReady = false;
LinkResult s_result;
WiFiServer s_server(8765);
WiFiClient s_client;
bool s_mdnsStarted = false;
uint32_t s_lastWifiStatusLog = 0;

void serviceClient() {
    if (WiFi.status() != WL_CONNECTED && millis() - s_lastWifiStatusLog >= 5000) {
        s_lastWifiStatusLog = millis();
        Serial.printf("link: WiFi status=%d\n", (int)WiFi.status());
    }
    if (WiFi.status() == WL_CONNECTED && !s_mdnsStarted) {
        s_mdnsStarted = MDNS.begin("perch");
        Serial.printf("link: ip=%s\n", WiFi.localIP().toString().c_str());
        Serial.printf("link: mdns=%s\n", s_mdnsStarted ? "perch.local" : "failed");
        if (s_mdnsStarted) MDNS.addService("pbrd", "tcp", 8765);
    }
    if (s_client && s_client.connected()) return;
    if (s_client) s_client.stop();
    s_client = s_server.available();
    if (s_client) s_client.setNoDelay(true);
}

int linkAvailable() {
    serviceClient();
    return s_client ? s_client.available() : 0;
}

int linkRead() {
    serviceClient();
    return s_client ? s_client.read() : -1;
}

size_t linkWrite(const uint8_t* data, size_t length) {
    serviceClient();
    if (!s_client || !s_client.connected()) return 0;
    return s_client.write(data, length);
}

uint16_t read16(const uint8_t* data) {
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

uint32_t read32(const uint8_t* data) {
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

void write16(uint8_t* output, uint16_t value) {
    output[0] = value & 0xff;
    output[1] = value >> 8;
}

void write32(uint8_t* output, uint32_t value) {
    output[0] = value & 0xff;
    output[1] = (value >> 8) & 0xff;
    output[2] = (value >> 16) & 0xff;
    output[3] = value >> 24;
}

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

bool readExact(uint8_t* output, size_t length, uint32_t timeoutMs) {
    const uint32_t start = millis();
    size_t received = 0;
    s_lastReadReceived = 0;
    while (received < length) {
        const int available = linkAvailable();
        if (available > 0) {
            const int value = linkRead();
            if (value >= 0) {
                if (output) output[received] = (uint8_t)value;
                received++;
                s_lastReadReceived = received;
                continue;
            }
        }
        if (timeoutMs == 0 || millis() - start >= timeoutMs) return false;
        delay(1);
    }
    return true;
}

bool sendBytes(const uint8_t* data, size_t length) {
    return linkWrite(data, length) == length;
}

bool sendFrame(uint8_t type, uint32_t transaction, uint16_t sequence,
               const uint8_t* payload, uint32_t length, uint16_t flags = 0) {
    if (length > LINK_MAX_PAYLOAD) return false;
    uint8_t header[20];
    memcpy(header, "PBRD", 4);
    header[4] = PROTOCOL_VERSION;
    header[5] = type;
    write16(header + 6, flags);
    write32(header + 8, transaction);
    write16(header + 12, sequence);
    write16(header + 14, 0);
    write32(header + 16, length);
    uint32_t crc = crc32Update(0, header, sizeof(header));
    if (length) crc = crc32Update(crc, payload, length);
    uint8_t crcBytes[4];
    write32(crcBytes, crc);
    return sendBytes(header, sizeof(header)) &&
           (length == 0 || sendBytes(payload, length)) && sendBytes(crcBytes, sizeof(crcBytes));
}

bool readFrame(Frame& frame, uint32_t timeoutMs = 2) {
    uint8_t magic[4];
    const uint32_t start = millis();
    while (millis() - start < timeoutMs || timeoutMs == 0) {
        if (!readExact(magic, 1, timeoutMs)) return false;
        if (magic[0] != 'P') continue;
        if (!readExact(magic + 1, 3, timeoutMs)) return false;
        if (memcmp(magic, "PBRD", 4)) continue;
        if (!readExact(s_header + 4, sizeof(s_header) - 4, timeoutMs)) return false;
        memcpy(s_header, magic, 4);
        const uint8_t version = s_header[4];
        const uint32_t length = read32(s_header + 16);
        if (version != PROTOCOL_VERSION || length > LINK_MAX_PAYLOAD) continue;
        frame.type = s_header[5];
        frame.flags = read16(s_header + 6);
        frame.transaction = read32(s_header + 8);
        frame.sequence = read16(s_header + 12);
        frame.payloadLength = length;
        if (length && !readExact(frame.payload, length, 500)) {
            char message[64];
            const int written = snprintf(message, sizeof(message),
                                         "link: payload timeout type=%u bytes=%lu got=%lu avail=%d",
                                         s_header[5], (unsigned long)length,
                                         (unsigned long)s_lastReadReceived, linkAvailable());
            if (written > 0) sendFrame(LOG, 0, 0, (const uint8_t*)message, written);
            return false;
        }
        uint8_t expectedCrcBytes[4];
        if (!readExact(expectedCrcBytes, sizeof(expectedCrcBytes), timeoutMs)) return false;
        uint32_t actualCrc = crc32Update(0, s_header, sizeof(s_header));
        if (length) actualCrc = crc32Update(actualCrc, frame.payload, length);
        if (actualCrc != read32(expectedCrcBytes)) continue;
        return true;
    }
    return false;
}

void sendAck(uint8_t originalType, uint32_t transaction, uint16_t sequence,
             uint32_t offset, uint8_t error) {
    uint8_t payload[8];
    payload[0] = originalType;
    write16(payload + 1, sequence);
    write32(payload + 3, offset);
    payload[7] = error;
    sendFrame(ACK, transaction, 0, payload, sizeof(payload));
}

void sendNack(uint8_t originalType, uint32_t transaction, uint16_t sequence,
              uint32_t offset, uint8_t error) {
    uint8_t payload[8];
    payload[0] = originalType;
    write16(payload + 1, sequence);
    write32(payload + 3, offset);
    payload[7] = error;
    sendFrame(NACK, transaction, 0, payload, sizeof(payload));
}

bool waitAck(uint8_t originalType, uint32_t transaction, uint16_t sequence,
             uint32_t offset, uint32_t timeoutMs, void (*onProgress)() = nullptr) {
    const uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        if (onProgress) onProgress();
        if (!readFrame(s_frame, 20)) continue;
        if (s_frame.type != ACK && s_frame.type != NACK) continue;
        if (s_frame.transaction != transaction || s_frame.payloadLength != 8) continue;
        const uint8_t original = s_frame.payload[0];
        const uint16_t acknowledgedSequence = read16(s_frame.payload + 1);
        const uint32_t acknowledgedOffset = read32(s_frame.payload + 3);
        const uint8_t error = s_frame.payload[7];
        if (original != originalType || acknowledgedSequence != sequence ||
            acknowledgedOffset != offset) continue;
        return s_frame.type == ACK && error == 0;
    }
    return false;
}

void resetTransaction() {
    if (s_fileActive) cacheWriterAbort();
    s_fileActive = false;
    s_fileTransaction = 0;
    s_fileSize = 0;
    s_fileCrc = 0;
    expectedSequence = 0;
    receivedBytes = 0;
}

void parseResult(const uint8_t* payload, uint32_t length) {
    char text[LINK_MAX_TEXT + 1];
    if (length > LINK_MAX_TEXT) return;
    memcpy(text, payload, length);
    text[length] = 0;
    LinkResult parsed;
    bool scientific = false;
    bool map = false;
    char* save = nullptr;
    for (char* line = strtok_r(text, "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
        char* separator = strchr(line, '=');
        if (!separator) continue;
        *separator = 0;
        const char* value = separator + 1;
        if (!strcmp(line, "scientific")) {
            snprintf(parsed.scientificName, sizeof(parsed.scientificName), "%s", value);
            scientific = true;
        } else if (!strcmp(line, "en")) {
            snprintf(parsed.englishName, sizeof(parsed.englishName), "%s", value);
        } else if (!strcmp(line, "confidence")) {
            parsed.confidence = strtof(value, nullptr);
        } else if (!strcmp(line, "speciesIndex")) {
            parsed.speciesIndex = (int32_t)strtol(value, nullptr, 10);
        } else if (!strcmp(line, "mapVersion")) {
            snprintf(parsed.mapVersion, sizeof(parsed.mapVersion), "%s", value);
            map = true;
        } else if (!strcmp(line, "cacheStatus")) {
            parsed.cacheStatus = (uint8_t)strtoul(value, nullptr, 10);
        }
    }
    if (!scientific || !map) return;
    s_result = parsed;
    s_resultReady = true;
}

void handleFileBegin(const Frame& frame) {
    resetTransaction();
    if (frame.payloadLength != 57) {
        sendNack(frame.type, frame.transaction, frame.sequence, 0, ERROR_GENERIC);
        return;
    }
    char name[48];
    memcpy(name, frame.payload + 1, sizeof(name));
    name[sizeof(name) - 1] = 0;
    const uint8_t kind = frame.payload[0];
    const uint32_t size = read32(frame.payload + 49);
    const uint32_t crc = read32(frame.payload + 53);
    if (!cacheWriterBegin(kind, name, size, crc)) {
        sendNack(frame.type, frame.transaction, frame.sequence, 0, ERROR_SD);
        return;
    }
    s_fileActive = true;
    s_fileTransaction = frame.transaction;
    s_fileSize = size;
    s_fileCrc = crc;
    expectedSequence = 0;
    receivedBytes = 0;
    sendAck(frame.type, frame.transaction, frame.sequence, 0, 0);
}

void handleFileData(const Frame& frame) {
    if (!s_fileActive || frame.transaction != s_fileTransaction) {
        sendNack(frame.type, frame.transaction, frame.sequence, receivedBytes, ERROR_GENERIC);
        return;
    }
    if (frame.sequence < expectedSequence) {
        sendAck(frame.type, frame.transaction, frame.sequence, receivedBytes, 0);
        return;
    }
    if (frame.sequence != expectedSequence || receivedBytes + frame.payloadLength > s_fileSize) {
        sendNack(frame.type, frame.transaction, expectedSequence, receivedBytes, ERROR_SEQUENCE);
        return;
    }
    if (!cacheWriterWrite(frame.payload, frame.payloadLength)) {
        sendNack(frame.type, frame.transaction, expectedSequence, receivedBytes, ERROR_SD);
        resetTransaction();
        return;
    }
    receivedBytes += frame.payloadLength;
    expectedSequence++;
    sendAck(frame.type, frame.transaction, frame.sequence, receivedBytes, 0);
}

void handleFileEnd(const Frame& frame) {
    if (frame.payloadLength != 4) {
        sendNack(frame.type, frame.transaction, expectedSequence, receivedBytes, ERROR_GENERIC);
        resetTransaction();
        return;
    }
    const uint32_t expectedCrc = read32(frame.payload);
    const bool valid = s_fileActive && frame.transaction == s_fileTransaction &&
                       frame.sequence == expectedSequence && receivedBytes == s_fileSize &&
                       expectedCrc == s_fileCrc && frame.payloadLength == 4;
    if (!valid) {
        sendNack(frame.type, frame.transaction, expectedSequence, receivedBytes, ERROR_CRC);
        resetTransaction();
        return;
    }
    if (!cacheWriterFinish()) {
        sendNack(frame.type, frame.transaction, expectedSequence, receivedBytes, ERROR_SD);
        resetTransaction();
        return;
    }
    sendAck(frame.type, frame.transaction, frame.sequence, receivedBytes, 0);
    resetTransaction();
}

void handleCacheQuery(const Frame& frame) {
    if (frame.payloadLength != 113) {
        sendNack(frame.type, frame.transaction, frame.sequence, 0, ERROR_GENERIC);
        return;
    }
    char name[48];
    char map[65];
    memcpy(name, frame.payload, sizeof(name));
    memcpy(map, frame.payload + 48, sizeof(map));
    name[sizeof(name) - 1] = 0;
    map[sizeof(map) - 1] = 0;
    CacheEntry entry;
    const CacheStatus status = cacheLookup(name, map, entry);
    sendAck(frame.type, frame.transaction, frame.sequence,
            status == CACHE_HIT ? CACHE_STICKER_BYTES : 0, status);
}
}

void linkReconnectWifi() {
    s_mdnsStarted = false;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    char ssid[36] = {0};
    char pass[68] = {0};
    if (wifiConfigLoad(ssid, sizeof(ssid), pass, sizeof(pass))) {
        WiFi.begin(ssid, pass);
        Serial.printf("link: connecting to saved WiFi ssid=%s\n", ssid);
    } else if (strlen(PERCH_WIFI_SSID)) {
        WiFi.begin(PERCH_WIFI_SSID, PERCH_WIFI_PASSWORD);
    } else {
        WiFi.begin();
    }
}

void linkInit() {
    cacheInit();
    resetTransaction();
    s_resultReady = false;
    linkReconnectWifi();
    s_server.begin();
    Serial.println("link: joining router LAN as perch.local:8765");
}

bool linkSendPcm(const uint8_t* data, size_t length, void (*onProgress)()) {
    if (!data || length != 288000) return false;
    const uint32_t transaction = ++s_pcmTransaction;
    if (transaction == 0) return false;
    const uint32_t crc = crc32Update(0, data, length);
    uint8_t startPayload[12];
    write32(startPayload, 48000);
    write32(startPayload + 4, length);
    write32(startPayload + 8, crc);
    if (!sendFrame(REC_START, transaction, 0, startPayload, sizeof(startPayload)) ||
        !waitAck(REC_START, transaction, 0, 0, 1500, onProgress)) return false;
    uint16_t sequence = 1;
    uint32_t offset = 0;
    while (offset < length) {
        const uint32_t wanted = length - offset > 2048 ? 2048 : length - offset;
        if (onProgress) onProgress();
        if (!sendFrame(REC_DATA, transaction, sequence, data + offset, wanted) ||
            !waitAck(REC_DATA, transaction, sequence, offset + wanted, 1500, onProgress)) return false;
        offset += wanted;
        sequence++;
    }
    uint8_t crcPayload[4];
    write32(crcPayload, crc);
    return sendFrame(REC_END, transaction, sequence, crcPayload, sizeof(crcPayload)) &&
           waitAck(REC_END, transaction, sequence, length, 1500, onProgress);
}

void linkService() {
    serviceClient();
}

void linkPoll() {
    if (!readFrame(s_frame)) return;
    switch (s_frame.type) {
        case FILE_BEGIN:
            handleFileBegin(s_frame);
            break;
        case FILE_DATA:
            handleFileData(s_frame);
            break;
        case FILE_END:
            handleFileEnd(s_frame);
            break;
        case CACHE_QUERY:
            handleCacheQuery(s_frame);
            break;
        case RESULT:
            parseResult(s_frame.payload, s_frame.payloadLength);
            break;
        case ABORT:
            resetTransaction();
            sendAck(s_frame.type, s_frame.transaction, s_frame.sequence, 0, 0);
            break;
        case LOG:
            break;
        default:
            sendNack(s_frame.type, s_frame.transaction, s_frame.sequence, 0, ERROR_GENERIC);
            break;
    }
}

void linkAbort() {
    sendFrame(ABORT, s_fileTransaction, expectedSequence, nullptr, 0);
    resetTransaction();
}

void linkLog(const char* message) {
    if (!message) return;
    sendFrame(LOG, 0, 0, (const uint8_t*)message, strnlen(message, LINK_MAX_TEXT));
}

bool linkTakeResult(LinkResult& result) {
    if (!s_resultReady) return false;
    result = s_result;
    s_resultReady = false;
    return true;
}
