#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr uint32_t MIC_SAMPLE_RATE = 48000;
constexpr uint32_t MIC_WINDOW_MS = 3000;
constexpr size_t MIC_WINDOW_BYTES = 288000;

uint8_t* micWindowBuffer();
size_t micRecordWindow(uint32_t sampleRate, uint32_t ms, uint8_t* out, size_t capacity,
                       void (*onProgress)() = nullptr);
bool micRunSelfTest();
