#include "result_ui.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <string.h>

#include "bird_data.h"
#include "board_config.h"
#include "chinese_text.h"
#include "display.h"
#include "galaxy.h"
#include "ui.h"

namespace {
const uint16_t C_BG = rgb565(12, 40, 72);
const uint16_t C_HEAD = rgb565(24, 132, 156);
const uint16_t C_TEXT = RGB565_WHITE;
const uint16_t C_ACCENT = RGB565_YELLOW;
const uint16_t C_RULE = rgb565(32, 200, 208);
#ifdef ESP_PLATFORM
uint16_t* s_footerPixels = nullptr;
uint16_t* ensureFooterPixels() {
    if (!s_footerPixels) {
        s_footerPixels = (uint16_t*)heap_caps_malloc(
            board::LCD_WIDTH * RESULT_FOOTER_H * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return s_footerPixels;
}
#else
uint16_t s_footerPixels[board::LCD_WIDTH * RESULT_FOOTER_H];
uint16_t* ensureFooterPixels() { return s_footerPixels; }
#endif

void panelFrame(int16_t x, int16_t y, int16_t width, int16_t height) {
    displayGfx().fillRect(x, y, width, 4, C_RULE);
    displayGfx().fillRect(x, y + height - 4, width, 4, C_RULE);
    displayGfx().fillRect(x, y, 4, height, C_RULE);
    displayGfx().fillRect(x + width - 4, y, 4, height, C_RULE);
}

void panelMessage(int16_t x, int16_t y, int16_t width, const char* text,
                  uint16_t background = RGB565_BLACK) {
    resultUiText(x, y, width, 32, text, 2, 1, C_TEXT, background);
}

void scaleSticker(uint16_t* pixels) {
    for (int16_t y = 0; y < RESULT_STICKER_SIZE; y++) {
        for (int16_t x = 0; x < RESULT_STICKER_SIZE; x++) {
            const int16_t sourceX = x * RESULT_STICKER_SOURCE_SIZE / RESULT_STICKER_SIZE;
            const int16_t sourceY = y * RESULT_STICKER_SOURCE_SIZE / RESULT_STICKER_SIZE;
            const uint16_t source = pixels[sourceY * RESULT_STICKER_SOURCE_SIZE + sourceX];
            pixels[y * RESULT_STICKER_SIZE + x] = source == RGB565_BLACK ? C_HEAD : source;
        }
    }
}

void centerFooterVisible() {
    if (!s_footerPixels) return;
    int top = RESULT_FOOTER_H;
    int bottom = -1;
    for (int y = 0; y < RESULT_FOOTER_H; y++) {
        for (int x = 0; x < board::LCD_WIDTH; x++) {
            if (s_footerPixels[y * board::LCD_WIDTH + x] == C_BG) continue;
            if (top == RESULT_FOOTER_H) top = y;
            bottom = y;
            break;
        }
    }
    if (bottom < 0) return;
    const int desiredTop = (RESULT_FOOTER_H - (bottom - top + 1)) / 2 - 4;
    const int targetTop = desiredTop < 0 ? 0 : desiredTop;
    const int shift = targetTop - top;
    if (shift < 0) {
        const int rows = RESULT_FOOTER_H + shift;
        memmove(s_footerPixels, s_footerPixels - shift * board::LCD_WIDTH,
                rows * board::LCD_WIDTH * sizeof(uint16_t));
        for (int i = rows * board::LCD_WIDTH; i < RESULT_FOOTER_H * board::LCD_WIDTH; i++) {
            s_footerPixels[i] = C_BG;
        }
    } else if (shift > 0) {
        const int rows = RESULT_FOOTER_H - shift;
        memmove(s_footerPixels + shift * board::LCD_WIDTH, s_footerPixels,
                rows * board::LCD_WIDTH * sizeof(uint16_t));
        for (int i = 0; i < shift * board::LCD_WIDTH; i++) s_footerPixels[i] = C_BG;
    }
}
}

TextFitResult resultUiText(int16_t x, int16_t y, int16_t width, int16_t height,
                           const char* text, uint8_t maxSize, uint8_t minSize,
                           uint16_t color, uint16_t background) {
    const bool missing = !text || !*text;
    if (missing) text = "暫無資料";
    char candidate[192];
    snprintf(candidate, sizeof(candidate), "%s", text);

    for (int size = maxSize; size >= (int)minSize; size--) {
        const int measured = uiTextWidth(candidate, (uint8_t)size);
        if (measured > 0 && measured <= width && size * 14 <= height) {
            uiDrawText(x, y, (uint8_t)size, color, background, candidate);
            if (missing) return TextFitResult::MISSING;
            return size == maxSize ? TextFitResult::OK : TextFitResult::SHRUNK;
        }
    }

    char truncated[192];
    snprintf(truncated, sizeof(truncated), "%s", candidate);
    while (uiTextWidth(candidate, minSize) > 0 && *truncated) {
        size_t cut = strlen(truncated);
        do {
            cut--;
        } while (cut > 0 && (((uint8_t)truncated[cut] & 0xC0) == 0x80));
        truncated[cut] = 0;
        snprintf(candidate, sizeof(candidate), "%s...", truncated);
        const int measured = uiTextWidth(candidate, minSize);
        if (measured > 0 && measured <= width && minSize * 14 <= height) {
            uiDrawText(x, y, minSize, color, background, candidate);
            return missing ? TextFitResult::MISSING : TextFitResult::ELLIPSIZED;
        }
    }

    snprintf(candidate, sizeof(candidate), "暫無資料");
    const int fallbackWidth = uiTextWidth(candidate, minSize);
    if (fallbackWidth > 0 && fallbackWidth <= width && minSize * 14 <= height) {
        uiDrawText(x, y, minSize, color, background, candidate);
    }
    Serial.printf("result: text fallback failed at (%d,%d), field %dx%d\n",
                  x, y, width, height);
    return TextFitResult::FAILED;
}

void resultUiDraw(const CacheEntry& entry, float confidence, const char* status) {
    displayGfx().fillScreen(C_BG);
    displayGfx().fillRect(0, 0, board::LCD_WIDTH, RESULT_HEADER_H, C_HEAD);
    displayGfx().fillRect(0, RESULT_HEADER_H - 4, board::LCD_WIDTH, 4, C_ACCENT);

    chineseTextSetWeight(600);
    resultUiText(8, 10, RESULT_LEFT_WIDTH, 32, entry.zh, 2, 1, RGB565_WHITE, C_HEAD);
    resultUiText(8, 46, RESULT_LEFT_WIDTH, 22, entry.scientific, 2, 1,
                 rgb565(208, 236, 240), C_HEAD);
    resultUiText(8, 70, RESULT_LEFT_WIDTH, 22, entry.authority, 2, 1,
                 rgb565(208, 236, 240), C_HEAD);
    chineseTextSetWeight(400);

    if (entry.hasSticker) {
        uint16_t* pixels = (uint16_t*)heap_caps_malloc(
            CACHE_STICKER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        const char* cacheName = entry.matchScientific[0] ? entry.matchScientific : entry.scientific;
        if (pixels && cacheReadSticker(cacheName, pixels,
                                       RESULT_STICKER_SOURCE_SIZE * RESULT_STICKER_SOURCE_SIZE)) {
            scaleSticker(pixels);
            displayGfx().draw16bitRGBBitmap(RESULT_STICKER_X, RESULT_STICKER_Y, pixels,
                                            RESULT_STICKER_SIZE, RESULT_STICKER_SIZE);
        } else {
            panelMessage(RESULT_STICKER_X + 4, RESULT_STICKER_Y + 20,
                         RESULT_STICKER_SIZE - 8, "貼紙讀取失敗", C_HEAD);
        }
        free(pixels);
    } else {
        panelMessage(RESULT_STICKER_X + 4, RESULT_STICKER_Y + 20,
                     RESULT_STICKER_SIZE - 8, "暫無貼紙", C_HEAD);
    }
    panelFrame(RESULT_ANIMATION_X, RESULT_ANIMATION_Y,
               RESULT_ANIMATION_W, RESULT_ANIMATION_H);
    const bool hasSynthesis = entry.speciesIndex >= 0 && entry.speciesIndex < SPECIES_COUNT;
    if (hasSynthesis) {
        galaxyInit(RESULT_ANIMATION_X + 4, RESULT_ANIMATION_Y + 4,
                   RESULT_ANIMATION_W - 8, RESULT_ANIMATION_H - 8);
        galaxyReset();
    } else {
        panelMessage(RESULT_ANIMATION_X + 8, RESULT_ANIMATION_Y + 18,
                     RESULT_ANIMATION_W - 16, "暫無合成音");
    }

    char footer[192];
    snprintf(footer, sizeof(footer), "BirdNET 置信度 %.0f%%", confidence * 100.0f);
    if (status && *status) {
        const size_t used = strlen(footer);
        snprintf(footer + used, sizeof(footer) - used, "  %s", status);
    }
    chineseTextSetWeight(600);
    const int footerLimit = board::LCD_WIDTH;
    const int footerWidth2 = uiTextWidth(footer, 2);
    const uint8_t footerSize = footerWidth2 > 0 && footerWidth2 < footerLimit ? 2 : 1;
    const int footerWidth = footerSize == 2 ? footerWidth2 : uiTextWidth(footer, footerSize);
    uint16_t* footerPixels = ensureFooterPixels();
    if (chineseTextReady() && footerPixels && footerWidth > 0 && footerWidth < footerLimit) {
        const int footerX = (board::LCD_WIDTH - footerWidth) / 2;
        for (int i = 0; i < board::LCD_WIDTH * RESULT_FOOTER_H; i++) footerPixels[i] = C_BG;
        chineseTextDrawBuffer(footerPixels, board::LCD_WIDTH, RESULT_FOOTER_H,
                              footerX, 2, footerSize, C_TEXT, C_BG, footer);
        centerFooterVisible();
        displayGfx().draw16bitRGBBitmap(0, RESULT_FOOTER_Y, footerPixels,
                                        board::LCD_WIDTH, RESULT_FOOTER_H);
    } else {
        const int footerX = footerWidth > 0 && footerWidth < footerLimit
                                ? (board::LCD_WIDTH - footerWidth) / 2
                                : 4;
        resultUiText(footerX, RESULT_FOOTER_Y + 8, footerLimit, 24, footer, 1, 1, C_TEXT);
    }
    chineseTextSetWeight(400);
}
