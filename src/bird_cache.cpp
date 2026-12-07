#include "bird_cache.h"

#include <Arduino.h>
#include <SdFat.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

extern SdFs s_sdfat;

namespace {
SemaphoreHandle_t s_sdMutex = nullptr;
FsFile s_writer;
bool s_writerActive = false;
uint8_t s_writerKind = 0;
uint32_t s_writerSize = 0;
uint32_t s_writerCrc = 0;
uint32_t s_writerExpectedCrc = 0;
uint32_t s_writerReceived = 0;
char s_writerName[48];
char s_partPath[96];
char s_finalPath[96];
bool s_lineOverflow = false;

struct SdGuard {
    SdGuard() { sdLock(); }
    ~SdGuard() { sdUnlock(); }
};

void copyText(char* destination, size_t capacity, const char* value) {
    if (!value || !*value) value = "暫無資料";
    snprintf(destination, capacity, "%s", value);
}

bool validScientific(const char* name) {
    if (!name || !isalpha((unsigned char)name[0])) return false;
    const size_t length = strlen(name);
    if (length == 0 || length >= 48 || strstr(name, "..")) return false;
    for (size_t i = 0; i < length; i++) {
        const unsigned char c = name[i];
        if (!isalnum(c) && c != '_' && c != '.' && c != '-') return false;
    }
    return true;
}

bool scientificPathName(const char* scientificName, char* output, size_t capacity) {
    if (!scientificName || !output || capacity < 2) return false;
    size_t length = 0;
    bool separator = false;
    for (const uint8_t* p = (const uint8_t*)scientificName; *p && length + 1 < capacity; p++) {
        const uint8_t c = *p;
        if (isalnum(c) || c == '_' || c == '.' || c == '-') {
            output[length++] = (char)c;
            separator = false;
        } else if (!separator) {
            output[length++] = '_';
            separator = true;
        }
    }
    output[length] = 0;
    return validScientific(output);
}

bool scientificMatches(const char* displayName, const char* safeName) {
    if (!displayName || !safeName) return false;
    while (true) {
        while (*displayName == ' ' || *displayName == '_') displayName++;
        while (*safeName == ' ' || *safeName == '_') safeName++;
        if (*displayName != *safeName) return false;
        if (!*displayName) return true;
        displayName++;
        safeName++;
    }
}

bool makePath(char* output, size_t capacity, const char* name, const char* filename) {
    if (!validScientific(name)) return false;
    const int written = snprintf(output, capacity, "/birds/%s/%s", name, filename);
    return written > 0 && (size_t)written < capacity;
}

const char* filenameFor(uint8_t kind, bool temporary) {
    if (kind == CACHE_FILE_STICKER) return temporary ? "sticker.part" : "sticker.rgb565";
    if (kind == CACHE_FILE_META) return temporary ? "meta.part" : "meta.txt";
    return nullptr;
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

bool crc32File(const char* path, uint32_t expectedSize, uint32_t& result) {
    FsFile file = s_sdfat.open(path, O_READ);
    if (!file || file.fileSize() != expectedSize) {
        file.close();
        return false;
    }
    uint8_t buffer[512];
    uint32_t crc = 0;
    uint32_t remaining = expectedSize;
    while (remaining) {
        const uint32_t wanted = remaining > sizeof(buffer) ? sizeof(buffer) : remaining;
        const int actual = file.read(buffer, wanted);
        if (actual <= 0 || (uint32_t)actual != wanted) {
            file.close();
            return false;
        }
        crc = crc32Update(crc, buffer, actual);
        remaining -= actual;
    }
    file.close();
    result = crc;
    return true;
}

bool nextLine(FsFile& file, char* line, size_t capacity) {
    size_t length = 0;
    int value = 0;
    while ((value = file.read()) >= 0) {
        if (value == '\n') break;
        if (length + 1 >= capacity) {
            s_lineOverflow = true;
            return false;
        }
        line[length++] = (char)value;
    }
    if (length && line[length - 1] == '\r') length--;
    line[length] = 0;
    return value >= 0 || length > 0;
}

void setMetaField(CacheEntry& entry, const char* key, const char* value) {
    if (!strcmp(key, "zh")) copyText(entry.zh, sizeof(entry.zh), value);
    else if (!strcmp(key, "en")) copyText(entry.en, sizeof(entry.en), value);
    else if (!strcmp(key, "scientific")) copyText(entry.scientific, sizeof(entry.scientific), value);
    else if (!strcmp(key, "matchScientific")) copyText(entry.matchScientific, sizeof(entry.matchScientific), value);
    else if (!strcmp(key, "authority")) copyText(entry.authority, sizeof(entry.authority), value);
    else if (!strcmp(key, "length")) copyText(entry.length, sizeof(entry.length), value);
    else if (!strcmp(key, "mass")) copyText(entry.mass, sizeof(entry.mass), value);
    else if (!strcmp(key, "months")) copyText(entry.months, sizeof(entry.months), value);
    else if (!strcmp(key, "places")) copyText(entry.places, sizeof(entry.places), value);
    else if (!strcmp(key, "recordCutoff")) copyText(entry.recordCutoff, sizeof(entry.recordCutoff), value);
    else if (!strcmp(key, "recordBasis")) copyText(entry.recordBasis, sizeof(entry.recordBasis), value);
    else if (!strcmp(key, "stickerCredit")) copyText(entry.stickerCredit, sizeof(entry.stickerCredit), value);
    else if (!strcmp(key, "dataCredit")) copyText(entry.dataCredit, sizeof(entry.dataCredit), value);
    else if (!strcmp(key, "sourceCredit")) copyText(entry.sourceCredit, sizeof(entry.sourceCredit), value);
}

bool parseMeta(FsFile& file, CacheEntry& entry, bool& formatOk, bool& mapOk,
               bool& scientificOk, bool& crcOk) {
    char line[256];
    s_lineOverflow = false;
    while (nextLine(file, line, sizeof(line))) {
        char* separator = strchr(line, '=');
        if (!separator) continue;
        *separator = 0;
        const char* key = line;
        const char* value = separator + 1;
        if (!strcmp(key, "formatVersion")) formatOk = !strcmp(value, "1");
        else if (!strcmp(key, "mapVersion")) {
            copyText(entry.mapVersion, sizeof(entry.mapVersion), value);
            mapOk = true;
        } else if (!strcmp(key, "speciesIndex")) {
            entry.speciesIndex = (int32_t)strtol(value, nullptr, 10);
        } else if (!strcmp(key, "stickerCrc")) {
            copyText(entry.stickerCrc, sizeof(entry.stickerCrc), value);
            crcOk = strlen(value) == 8;
        } else if (!strcmp(key, "scientific")) {
            scientificOk = true;
        }
        setMetaField(entry, key, value);
    }
    return !s_lineOverflow;
}

bool validatePair(const char* scientificName, const CacheEntry& entry) {
    char stickerPath[96];
    if (!makePath(stickerPath, sizeof(stickerPath), scientificName, "sticker.rgb565")) return false;
    uint32_t actualCrc = 0;
    if (!crc32File(stickerPath, CACHE_STICKER_BYTES, actualCrc)) return false;
    const uint32_t expectedCrc = (uint32_t)strtoul(entry.stickerCrc, nullptr, 16);
    return actualCrc == expectedCrc;
}

bool readMetaValue(const char* path, const char* wanted, char* output, size_t capacity) {
    FsFile file = s_sdfat.open(path, O_READ);
    if (!file) return false;
    char line[256];
    bool found = false;
    while (!found && nextLine(file, line, sizeof(line))) {
        char* separator = strchr(line, '=');
        if (!separator) continue;
        *separator = 0;
        if (strcmp(line, wanted)) continue;
        copyText(output, capacity, separator + 1);
        found = true;
    }
    file.close();
    return found;
}

void removePart() {
    if (s_writerActive) {
        s_writer.close();
        if (s_partPath[0]) s_sdfat.remove(s_partPath);
    }
    s_writerActive = false;
}
}

void cacheInit() {
    if (!s_sdMutex) s_sdMutex = xSemaphoreCreateMutex();
}

void sdLock() {
    cacheInit();
    if (s_sdMutex) xSemaphoreTake(s_sdMutex, portMAX_DELAY);
}

void sdUnlock() {
    if (s_sdMutex) xSemaphoreGive(s_sdMutex);
}

CacheStatus cacheLookup(const char* scientificName, const char* mapVersion, CacheEntry& entry) {
    SdGuard guard;
    memset(&entry, 0, sizeof(entry));
    entry.speciesIndex = -1;
    copyText(entry.zh, sizeof(entry.zh), nullptr);
    copyText(entry.en, sizeof(entry.en), nullptr);
    copyText(entry.scientific, sizeof(entry.scientific), nullptr);
    copyText(entry.authority, sizeof(entry.authority), nullptr);
    copyText(entry.length, sizeof(entry.length), nullptr);
    copyText(entry.mass, sizeof(entry.mass), nullptr);
    copyText(entry.months, sizeof(entry.months), nullptr);
    copyText(entry.places, sizeof(entry.places), nullptr);
    copyText(entry.recordCutoff, sizeof(entry.recordCutoff), nullptr);
    copyText(entry.recordBasis, sizeof(entry.recordBasis), nullptr);
    copyText(entry.stickerCredit, sizeof(entry.stickerCredit), nullptr);
    copyText(entry.dataCredit, sizeof(entry.dataCredit), nullptr);
    copyText(entry.sourceCredit, sizeof(entry.sourceCredit), nullptr);
    copyText(entry.stickerCrc, sizeof(entry.stickerCrc), nullptr);
    copyText(entry.mapVersion, sizeof(entry.mapVersion), mapVersion);
    if (!mapVersion || !*mapVersion) return CACHE_CORRUPT;
    char safeName[48];
    if (!scientificPathName(scientificName, safeName, sizeof(safeName))) return CACHE_CORRUPT;
    if (!s_sdfat.card()) return CACHE_SD_ERROR;

    char metaPath[96];
    char stickerPath[96];
    if (!makePath(metaPath, sizeof(metaPath), safeName, "meta.txt") ||
        !makePath(stickerPath, sizeof(stickerPath), safeName, "sticker.rgb565")) {
        return CACHE_CORRUPT;
    }
    if (!s_sdfat.exists(metaPath) || !s_sdfat.exists(stickerPath)) return CACHE_MISS;
    FsFile meta = s_sdfat.open(metaPath, O_READ);
    if (!meta || meta.fileSize() == 0 || meta.fileSize() > CACHE_META_MAX) {
        meta.close();
        return CACHE_SD_ERROR;
    }
    bool formatOk = false;
    bool mapOk = false;
    bool scientificOk = false;
    bool crcOk = false;
    const bool parsed = parseMeta(meta, entry, formatOk, mapOk, scientificOk, crcOk);
    meta.close();
    if (!parsed || !formatOk || !mapOk || !scientificOk || !crcOk) return CACHE_CORRUPT;
    if (strcmp(entry.mapVersion, mapVersion)) return CACHE_STALE;
    const char* matchName = entry.matchScientific[0] ? entry.matchScientific : entry.scientific;
    if (!scientificMatches(entry.scientific, scientificName) &&
        !scientificMatches(matchName, scientificName)) return CACHE_CORRUPT;
    auto isMissing = [](const char* s) {
        return !s || !s[0] || !strcmp(s, "暫無資料") || !strcmp(s, "暂无资料");
    };
    if (isMissing(entry.zh) ||
        isMissing(entry.scientific) ||
        isMissing(entry.authority) ||
        entry.speciesIndex < -1) return CACHE_CORRUPT;
    if (!validatePair(safeName, entry)) return CACHE_CORRUPT;
    entry.hasSticker = true;
    return CACHE_HIT;
}

bool cacheReadSticker(const char* scientificName, uint16_t* output, size_t pixels) {
    SdGuard guard;
    if (!output || pixels != CACHE_STICKER_BYTES / sizeof(uint16_t)) return false;
    char safeName[48];
    if (!scientificPathName(scientificName, safeName, sizeof(safeName))) return false;
    char path[96];
    if (!makePath(path, sizeof(path), safeName, "sticker.rgb565")) return false;
    FsFile file = s_sdfat.open(path, O_READ);
    if (!file || file.fileSize() != CACHE_STICKER_BYTES) {
        file.close();
        return false;
    }
    uint8_t* destination = (uint8_t*)output;
    size_t remaining = CACHE_STICKER_BYTES;
    while (remaining) {
        const size_t wanted = remaining > 512 ? 512 : remaining;
        const int actual = file.read(destination, wanted);
        if (actual <= 0 || (size_t)actual != wanted) {
            file.close();
            return false;
        }
        destination += actual;
        remaining -= actual;
    }
    file.close();
    return true;
}

bool cacheWriterBegin(uint8_t kind, const char* scientificName, uint32_t size, uint32_t crc) {
    SdGuard guard;
    removePart();
    const char* part = filenameFor(kind, true);
    const char* final = filenameFor(kind, false);
    if (!part || !final || !validScientific(scientificName) || !s_sdfat.card()) return false;
    if ((kind == CACHE_FILE_STICKER && size != CACHE_STICKER_BYTES) ||
        (kind == CACHE_FILE_META && (size == 0 || size > CACHE_META_MAX))) return false;
    if (!makePath(s_partPath, sizeof(s_partPath), scientificName, part) ||
        !makePath(s_finalPath, sizeof(s_finalPath), scientificName, final)) return false;
    if (!s_sdfat.exists("/birds")) s_sdfat.mkdir("/birds");
    char directory[64];
    if (snprintf(directory, sizeof(directory), "/birds/%s", scientificName) >= (int)sizeof(directory)) return false;
    if (!s_sdfat.exists(directory)) s_sdfat.mkdir(directory);
    s_writer = s_sdfat.open(s_partPath, O_WRITE | O_CREAT | O_TRUNC);
    if (!s_writer) {
        s_partPath[0] = 0;
        s_finalPath[0] = 0;
        return false;
    }
    s_writerActive = true;
    s_writerKind = kind;
    copyText(s_writerName, sizeof(s_writerName), scientificName);
    s_writerSize = size;
    s_writerCrc = 0;
    s_writerExpectedCrc = crc;
    s_writerReceived = 0;
    return true;
}

bool cacheWriterWrite(const uint8_t* data, size_t length) {
    SdGuard guard;
    if (!s_writerActive || !data || length == 0 || s_writerReceived + length > s_writerSize) return false;
    if (s_writer.write(data, length) != length) return false;
    s_writerReceived += length;
    s_writerCrc = crc32Update(s_writerCrc, data, length);
    return true;
}

bool cacheWriterFinish() {
    SdGuard guard;
    if (!s_writerActive || s_writerReceived != s_writerSize) {
        removePart();
        return false;
    }
    s_writer.sync();
    s_writer.close();
    uint32_t actualCrc = 0;
    bool ok = crc32File(s_partPath, s_writerSize, actualCrc) && actualCrc == s_writerExpectedCrc;
    if (ok && s_writerKind == CACHE_FILE_META) {
        char expectedStickerCrc[9];
        if (!readMetaValue(s_partPath, "stickerCrc", expectedStickerCrc, sizeof(expectedStickerCrc))) {
            ok = false;
        } else {
            char stickerPath[96];
            makePath(stickerPath, sizeof(stickerPath), s_writerName, "sticker.rgb565");
            uint32_t stickerCrc = 0;
            ok = crc32File(stickerPath, CACHE_STICKER_BYTES, stickerCrc) &&
                 stickerCrc == (uint32_t)strtoul(expectedStickerCrc, nullptr, 16);
        }
    }
    if (ok) {
        if (s_sdfat.exists(s_finalPath)) s_sdfat.remove(s_finalPath);
        ok = s_sdfat.rename(s_partPath, s_finalPath);
    }
    if (!ok) s_sdfat.remove(s_partPath);
    s_writerActive = false;
    return ok;
}

void cacheWriterAbort() {
    SdGuard guard;
    removePart();
}
