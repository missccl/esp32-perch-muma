#include "display.h"

#include <Arduino.h>
#include <driver/ledc.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdlib.h>

#include "board_config.h"

// Arduino_ESP32SPI takes Arduino's bus index on ESP32-S3: FSPI (0) = SPI2,
// HSPI (1) = SPI3. Passing ESP-IDF's SPI3_HOST (2) indexes past the 2-entry
// _spi_bus_array and crashes before the ST7789 is initialized.
static Arduino_ESP32SPI s_bus(
    board::LCD_DC, board::LCD_CS, board::LCD_SCLK, board::LCD_MOSI,
    GFX_NOT_DEFINED, HSPI, false);
static Arduino_ST7789 s_gfx(
    &s_bus, board::LCD_RST, 0, true, board::LCD_WIDTH, board::LCD_HEIGHT);

PsramCanvas::PsramCanvas(int16_t w, int16_t h, int16_t x, int16_t y)
    : Arduino_Canvas(w, h, &s_gfx, x, y) {}

bool PsramCanvas::begin(int32_t) {
    if (_framebuffer) return true;
    const size_t bytes = (size_t)width() * (size_t)height() * sizeof(uint16_t);
    _framebuffer = (uint16_t*)heap_caps_aligned_alloc(
        16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return _framebuffer != nullptr;
}

static bool clipSegment(float& x0, float& y0, float& x1, float& y1,
                        int16_t w, int16_t h, float margin) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    float t0 = 0.0f;
    float t1 = 1.0f;

    const auto test = [&](float p, float q) {
        if (p == 0.0f) return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
        return true;
    };

    if (!test(-dx, x0 + margin) || !test(dx, (float)w - 1.0f + margin - x0)
        || !test(-dy, y0 + margin) || !test(dy, (float)h - 1.0f + margin - y0)) {
        return false;
    }

    const float nx0 = x0 + t0 * dx;
    const float ny0 = y0 + t0 * dy;
    const float nx1 = x0 + t1 * dx;
    const float ny1 = y0 + t1 * dy;
    x0 = nx0;
    y0 = ny0;
    x1 = nx1;
    y1 = ny1;
    return true;
}

void PsramCanvas::drawSpot(int32_t x, int32_t y, float r, uint16_t color) {
    if (!_framebuffer || !isfinite(r) || r <= 0.0f) return;
    const float maxDimension = (float)(width() > height() ? width() : height());
    if (r > maxDimension * 2.0f) return;
    const float fx = (float)x;
    const float fy = (float)y;
    if (fx + r < 0.0f || fy + r < 0.0f
        || fx - r > (float)(width() - 1) || fy - r > (float)(height() - 1)) {
        return;
    }

    int16_t radius = (int16_t)(r + 0.5f);
    if (radius < 1) radius = 1;
    fillCircle(x, y, radius, color);
}

void PsramCanvas::drawWedgeLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                float r0, float r1, uint16_t color) {
    if (!_framebuffer || !isfinite(r0) || !isfinite(r1)) return;
    if (r0 < 0.0f) r0 = 0.0f;
    if (r1 < 0.0f) r1 = 0.0f;

    const float maxR = r0 > r1 ? r0 : r1;
    const float maxDimension = (float)(width() > height() ? width() : height());
    if (maxR > maxDimension * 2.0f) return;

    float fx0 = (float)x0;
    float fy0 = (float)y0;
    float fx1 = (float)x1;
    float fy1 = (float)y1;
    if (fmaxf(fx0, fx1) + maxR < 0.0f || fmaxf(fy0, fy1) + maxR < 0.0f
        || fminf(fx0, fx1) - maxR > (float)(width() - 1)
        || fminf(fy0, fy1) - maxR > (float)(height() - 1)) {
        return;
    }
    if (!clipSegment(fx0, fy0, fx1, fy1, width(), height(), maxR)) return;

    const float dx = fx1 - fx0;
    const float dy = fy1 - fy0;
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.0f) {
        drawSpot((int32_t)lroundf(fx1), (int32_t)lroundf(fy1), maxR, color);
        return;
    }

    const float px = -dy / len;
    const float py = dx / len;
    const int16_t ax0 = (int16_t)lroundf(fx0 + px * r0);
    const int16_t ay0 = (int16_t)lroundf(fy0 + py * r0);
    const int16_t bx0 = (int16_t)lroundf(fx0 - px * r0);
    const int16_t by0 = (int16_t)lroundf(fy0 - py * r0);
    const int16_t ax1 = (int16_t)lroundf(fx1 + px * r1);
    const int16_t ay1 = (int16_t)lroundf(fy1 + py * r1);
    const int16_t bx1 = (int16_t)lroundf(fx1 - px * r1);
    const int16_t by1 = (int16_t)lroundf(fy1 - py * r1);

    fillTriangle(ax0, ay0, ax1, ay1, bx1, by1, color);
    fillTriangle(ax0, ay0, bx1, by1, bx0, by0, color);
    drawSpot((int32_t)lroundf(fx0), (int32_t)lroundf(fy0), r0, color);
    drawSpot((int32_t)lroundf(fx1), (int32_t)lroundf(fy1), r1, color);
}

static constexpr ledc_mode_t BACKLIGHT_MODE = LEDC_LOW_SPEED_MODE;
static constexpr ledc_timer_t BACKLIGHT_TIMER = LEDC_TIMER_0;
static constexpr ledc_channel_t BACKLIGHT_CHANNEL = LEDC_CHANNEL_0;
static constexpr ledc_timer_bit_t BACKLIGHT_BITS = LEDC_TIMER_10_BIT;
static constexpr uint32_t BACKLIGHT_HZ = 25000;
static constexpr uint32_t BACKLIGHT_FULL = (1u << BACKLIGHT_BITS) - 1;

static void setBacklightDuty(uint32_t duty) {
    if (duty > BACKLIGHT_FULL) duty = BACKLIGHT_FULL;
    ledc_set_duty(BACKLIGHT_MODE, BACKLIGHT_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_MODE, BACKLIGHT_CHANNEL);
}

static void backlightBegin() {
    // Match SpotPear's xiaozhi PwmBacklight directly via ESP-IDF LEDC so
    // output_invert is applied atomically and duty=1023 keeps a true 25 kHz PWM
    // instead of Arduino ledcWrite's 1023->1024 steady-DC promotion.
    ledc_timer_config_t timer = {};
    timer.speed_mode = BACKLIGHT_MODE;
    timer.duty_resolution = BACKLIGHT_BITS;
    timer.timer_num = BACKLIGHT_TIMER;
    timer.freq_hz = BACKLIGHT_HZ;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&timer);

    ledc_channel_config_t channel = {};
    channel.gpio_num = board::LCD_BL;
    channel.speed_mode = BACKLIGHT_MODE;
    channel.channel = BACKLIGHT_CHANNEL;
    channel.intr_type = LEDC_INTR_DISABLE;
    channel.timer_sel = BACKLIGHT_TIMER;
    channel.duty = BACKLIGHT_FULL;
    channel.hpoint = 0;
    channel.flags.output_invert = board::LCD_BL_ACTIVE_LOW ? 1 : 0;
    ledc_channel_config(&channel);
}

bool boardDisplayBegin() {
    backlightBegin();
    if (!s_gfx.begin(40000000)) return false;
    // SpotPear ST7789 panel tweak shipped with their 1.54 firmware.
    // Arduino_ESP32SPI::writeC8D8 does not toggle CS, so bracket with beginWrite/endWrite.
    s_bus.beginWrite();
    s_bus.writeC8D8(0xBB, 0x38);
    s_bus.endWrite();
    s_gfx.fillScreen(RGB565_WHITE);
    s_gfx.setTextColor(RGB565_BLACK, RGB565_WHITE);
    s_gfx.setTextSize(3);
    s_gfx.setCursor(48, 96);
    s_gfx.print("PERCH");
    return true;
}

Arduino_GFX& displayGfx() { return s_gfx; }

void displaySetBrightness(uint8_t value) {
    setBacklightDuty((uint32_t)value * BACKLIGHT_FULL / 255);
}

void displaySetSleep(bool sleep) {
    if (sleep) {
        s_gfx.displayOff();
        setBacklightDuty(0);
    } else {
        s_gfx.displayOn();
        setBacklightDuty(BACKLIGHT_FULL);
    }
}
