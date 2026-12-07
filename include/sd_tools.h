#pragma once

#include <stdint.h>

void sdToolsPrintInfo();
bool sdToolsDiagnose();
bool sdToolsFormat();

// Isolated in its own translation unit to avoid FS.h / SdFat.h collisions.
bool sdToolsProbeSdmmc1Bit(uint64_t& cardSizeBytes, uint8_t& cardTypeOut);
