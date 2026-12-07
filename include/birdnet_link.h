#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr size_t LINK_MAX_PAYLOAD = 2048;
constexpr size_t LINK_MAX_PATH = 128;
constexpr size_t LINK_MAX_TEXT = 2048;

struct LinkResult {
    int32_t speciesIndex = -1;
    float confidence = 0.0f;
    char scientificName[48] = {0};
    char englishName[64] = {0};
    char mapVersion[65] = {0};
    uint8_t cacheStatus = 1;
};

void linkInit();
void linkReconnectWifi();
void linkService();
bool linkSendPcm(const uint8_t* data, size_t length, void (*onProgress)() = nullptr);
void linkPoll();
void linkAbort();
void linkLog(const char* message);
bool linkTakeResult(LinkResult& result);
