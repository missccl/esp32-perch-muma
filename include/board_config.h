#pragma once

#include <stdint.h>

// SpotPear ESP32-S3-AI-1.54-MUMA (N16R8).
// Pins follow the SpotPear wiki and the V2 schematic netlist
// (ESP32-1.54inch-AI), cross-checked with the xiaozhi board port
// sp-esp32-s3-1.54-muma.

namespace board {
constexpr int16_t LCD_WIDTH = 240;
constexpr int16_t LCD_HEIGHT = 240;
constexpr int8_t LCD_MOSI = 2;
constexpr int8_t LCD_SCLK = 4;
constexpr int8_t LCD_CS = 5;
constexpr int8_t LCD_DC = 47;
constexpr int8_t LCD_RST = 38;
constexpr int8_t LCD_BL = 42;
// Backlight is an inverted 25 kHz PWM, the same drive SpotPear ships.
// A steady GPIO level only glows. Full duty with the output inverted is fully on.
constexpr bool LCD_BL_ACTIVE_LOW = true;

// CST816 touch, its own I2C bus (not the codec bus).
constexpr int8_t TP_SDA = 11;
constexpr int8_t TP_SCL = 7;
constexpr int8_t TP_INT = 12;
constexpr int8_t TP_RST = 6;

// ES8311. DOUT drives the codec DSDIN pin; DIN reads ASDOUT (microphone).
constexpr int8_t I2S_MCLK = 16;
constexpr int8_t I2S_BCLK = 9;
constexpr int8_t I2S_LRCK = 45;
constexpr int8_t I2S_DOUT = 8;
constexpr int8_t I2S_DIN = 10;
constexpr int8_t PA_CTRL = 46;
constexpr int8_t IIC_SDA = 15;
constexpr int8_t IIC_SCL = 14;

// TF socket wired as SPI (SDMMC pin names on the wiki: D3=CS, CMD=MOSI, D0=MISO).
constexpr int8_t SD_SCK = 17;
constexpr int8_t SD_MOSI = 18;
constexpr int8_t SD_MISO = 21;
constexpr int8_t SD_CS = 13;

// Side keys: BOOT is GPIO0. GPIO3 holds the SpotPear battery power latch / rail on.
// The touch screen is the second click.
constexpr int8_t PIN_BOOT = 0;
constexpr int8_t POWER_HOLD = 3;
}
