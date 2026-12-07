#include "sd_tools.h"

#include <Arduino.h>
#include <SD_MMC.h>

#include "board_config.h"

bool sdToolsProbeSdmmc1Bit(uint64_t& cardSizeBytes, uint8_t& cardTypeOut) {
    cardSizeBytes = 0;
    cardTypeOut = 0;

    // In 1-bit SDMMC mode, D3 (CS) must stay HIGH so the card does not latch
    // into SPI mode during power-up / reset probing.
    pinMode(board::SD_CS, OUTPUT);
    digitalWrite(board::SD_CS, HIGH);
    delay(10);

    SD_MMC.end();
    if (!SD_MMC.setPins(board::SD_SCK, board::SD_MOSI, board::SD_MISO)) {
        return false;
    }
    const bool ok = SD_MMC.begin("/sdprobe", true, false, SDMMC_FREQ_DEFAULT, 2);
    if (ok) {
        cardTypeOut = (uint8_t)SD_MMC.cardType();
        cardSizeBytes = SD_MMC.cardSize();
    }
    SD_MMC.end();
    return ok && cardTypeOut != CARD_NONE;
}
