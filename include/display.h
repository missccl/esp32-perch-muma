#pragma once

#include <Arduino_GFX_Library.h>

class PsramCanvas : public Arduino_Canvas {
public:
    PsramCanvas(int16_t w, int16_t h, int16_t x, int16_t y);

    bool begin(int32_t speed = GFX_SKIP_OUTPUT_BEGIN) override;
    void drawSpot(int32_t x, int32_t y, float r, uint16_t color);
    void drawWedgeLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                       float r0, float r1, uint16_t color);
};

bool boardDisplayBegin();
Arduino_GFX& displayGfx();
void displaySetBrightness(uint8_t value);
void displaySetSleep(bool sleep);

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}
