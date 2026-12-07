#pragma once

#include <stddef.h>
#include <stdint.h>

#include "bird_cache.h"
#include "birdnet_link.h"

bool cloudRecognizePcm(const uint8_t* pcm, size_t pcmBytes,
                       LinkResult& outResult, CacheEntry& outEntry,
                       char* errBuf, size_t errCap);
bool cloudTestHealth();
