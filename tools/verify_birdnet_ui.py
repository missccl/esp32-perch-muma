#!/usr/bin/env python3
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]

ARDUINO_STUB = r'''
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
class FakeSerial {
public:
    int messages = 0;
    template <typename... Args> void printf(Args...) { messages++; }
    template <typename... Args> void println(Args...) { messages++; }
};
static FakeSerial Serial;
static uint32_t millis() { static uint32_t now = 0; return now += 40; }
'''

HEAP_STUB = r'''
#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
'''

DISPLAY_STUB = r'''
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b);
static std::vector<std::string> radarCardinals;
static std::vector<int16_t> cardinalX, cardinalY, cardinalSize;
static std::vector<uint16_t> cardinalForeground, cardinalBackground;
static std::vector<uint8_t> cardinalTransparent;
static std::string builtInStatus;
static int builtInStatusX = -1, builtInStatusY = -1, builtInStatusSize = 0;
static uint16_t builtInStatusColor = 0;
static bool builtInStatusHasBackground = false;
static std::vector<std::string> builtInTexts;
static std::vector<int16_t> builtInX, builtInY, builtInSize;
class FakeDisplay {
public:
    int bitmapCalls = 0;
    int footerBitmaps = 0;
    int16_t footerBitmapY = -1;
    std::vector<uint16_t> footerPixels;
    int16_t bitmapX = -1, bitmapY = -1, bitmapW = -1, bitmapH = -1;
    std::vector<uint16_t> bitmapPixels;
    int fillCalls = 0;
    int stickerBorderCalls = 0;
    int animationBorder = 0;
    uint16_t animationColor = 0;
    uint16_t screenColor = 0;
    uint16_t headerColor = 0;
    int headerRule = 0;
    uint16_t headerRuleColor = 0;
    int transparentBitmaps = 0;
    uint16_t transparentColor = 0;
    int radarAreaClears = 0;
    int radarSpans = 0;
    bool radarSpanHasBackground = false;
    int statusClears = 0;
    int confidenceClearY = -1;
    void fillScreen(uint16_t color) { fillCalls++; screenColor = color; }
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
        if (x == 180 && y == 0 && w == 60 && h == 20 && color == rgb565(4, 10, 28)) statusClears++;
        if (x == 180 && w == 60 && color == rgb565(4, 10, 28)) confidenceClearY = y;
        if (x == 36 && y == 36 && w == 168 && h == 168 && color == 0x0000) radarAreaClears++;
        if (x == 0 && y == 0 && w == 240 && h == 108) headerColor = color;
        if (x == 0 && y == 104 && w == 240) {
            headerRule = h;
            headerRuleColor = color;
        }
        if (x == 306 && y == 10) stickerBorderCalls++;
        if (x == 1 && y == 124 && w == 238) {
            animationBorder = h;
            animationColor = color;
        }
    }
    void drawRect(int16_t, int16_t, int16_t, int16_t, uint16_t) {}
    void drawLine(int16_t, int16_t, int16_t, int16_t, uint16_t color);
    void drawCircle(int16_t, int16_t, int16_t, uint16_t);
    void fillCircle(int16_t, int16_t, int16_t, uint16_t);
    void fillTriangle(int16_t, int16_t, int16_t, int16_t, int16_t, int16_t, uint16_t);
    void draw16bitRGBBitmap(int16_t x, int16_t y, uint16_t* pixels, int16_t w, int16_t h) {
        bitmapCalls++;
        if (w == 240 && h == 40) {
            footerBitmaps++;
            footerBitmapY = y;
            footerPixels.assign(pixels, pixels + 240 * 40);
            return;
        }
        bitmapX = x; bitmapY = y; bitmapW = w; bitmapH = h;
        if (h == 1 && x >= 60 && x < 420 && y >= 60 && y < 420) {
            radarSpans++;
            for (int i = 0; i < w; i++) {
                if (pixels[i] == rgb565(12, 40, 72)) radarSpanHasBackground = true;
            }
        }
        bitmapPixels.assign(pixels, pixels + (size_t)w * h);
    }
    void draw16bitRGBBitmapWithTranColor(int16_t, int16_t, uint16_t*, uint16_t color, int16_t, int16_t) {
        transparentBitmaps++;
        transparentColor = color;
    }
    uint8_t textSize = 1;
    uint16_t textForeground = 0, textBackground = 0;
    bool textHasBackground = false;
    int16_t cursorX = 0, cursorY = 0;
    void setTextSize(uint8_t size) { textSize = size; }
    void setTextColor(uint16_t foreground, uint16_t background) {
        textForeground = foreground;
        textBackground = background;
        textHasBackground = true;
    }
    void setTextColor(uint16_t foreground) {
        textForeground = foreground;
        textHasBackground = false;
    }
    void setCursor(int16_t x, int16_t y) { cursorX = x; cursorY = y; }
    void print(const char* text) {
        builtInTexts.emplace_back(text);
        builtInX.push_back(cursorX);
        builtInY.push_back(cursorY);
        builtInSize.push_back(textSize);
        if (strlen(text) == 1 && strchr("NESW", text[0])) {
            radarCardinals.emplace_back(text);
            cardinalX.push_back(cursorX);
            cardinalY.push_back(cursorY);
            cardinalSize.push_back(textSize);
            cardinalForeground.push_back(textForeground);
            cardinalBackground.push_back(textBackground);
            cardinalTransparent.push_back(!textHasBackground);
        } else if (!strcmp(text, "AI") || !strcmp(text, "REC") || !strcmp(text, "TX")) {
            builtInStatus = text;
            builtInStatusX = cursorX;
            builtInStatusY = cursorY;
            builtInStatusSize = textSize;
            builtInStatusColor = textForeground;
            builtInStatusHasBackground = textHasBackground;
        }
    }
};
static FakeDisplay s_display;
static int radarLineCalls = 0;
static int radarCircleCalls = 0;
static int radarFilledCircleCalls = 0;
static int radarTriangleCalls = 0;
static std::vector<uint16_t> radarLineColors;
void FakeDisplay::drawLine(int16_t, int16_t, int16_t, int16_t, uint16_t color) {
    radarLineCalls++;
    radarLineColors.push_back(color);
}
void FakeDisplay::drawCircle(int16_t, int16_t, int16_t, uint16_t) { radarCircleCalls++; }
void FakeDisplay::fillCircle(int16_t, int16_t, int16_t, uint16_t) { radarFilledCircleCalls++; }
void FakeDisplay::fillTriangle(int16_t, int16_t, int16_t, int16_t, int16_t, int16_t, uint16_t) {
    radarTriangleCalls++;
}
static FakeDisplay& displayGfx() { return s_display; }
static int canvasX = -1, canvasY = -1, canvasW = -1, canvasH = -1, canvasFlushes = 0;
class PsramCanvas : public FakeDisplay {
public:
    std::vector<uint16_t> pixels;
    int16_t width;
    int16_t height;
    PsramCanvas(int16_t w, int16_t h, int16_t x, int16_t y)
        : pixels(w * h, 0), width(w), height(h) {
        canvasW = w; canvasH = h; canvasX = x; canvasY = y;
    }
    bool begin(int = 0) { return true; }
    uint16_t canvasBackground = 0;
    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) {
        FakeDisplay::drawLine(x0, y0, x1, y1, color);
        const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
        const int sx = x0 < x1 ? 1 : -1;
        const int dy = y1 > y0 ? y0 - y1 : y1 - y0;
        const int sy = y0 < y1 ? 1 : -1;
        int error = dx + dy;
        while (true) {
            if (x0 >= 0 && x0 < width && y0 >= 0 && y0 < height) pixels[y0 * width + x0] = color;
            if (x0 == x1 && y0 == y1) break;
            const int doubled = error * 2;
            if (doubled >= dy) { error += dy; x0 += sx; }
            if (doubled <= dx) { error += dx; y0 += sy; }
        }
    }
    void fillScreen(uint16_t color) {
        canvasBackground = color;
        for (uint16_t& pixel : pixels) pixel = color;
    }
    uint16_t* getFramebuffer() { return pixels.data(); }
    void draw16bitRGBBitmapWithTranColor(int16_t x, int16_t y, uint16_t* source,
                                         uint16_t color, int16_t w, int16_t h) {
        transparentBitmaps++;
        transparentColor = color;
        for (int row = 0; row < h; row++) {
            for (int col = 0; col < w; col++) {
                const uint16_t pixel = source[row * w + col];
                if (pixel != color) pixels[(y + row) * width + x + col] = pixel;
            }
        }
    }
    void flush() { canvasFlushes++; }
};
constexpr uint16_t RGB565_BLACK = 0x0000;
constexpr uint16_t RGB565_WHITE = 0xFFFF;
constexpr uint16_t RGB565_YELLOW = 0xFD20;
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}
'''

TEST_SOURCE = r'''
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "src/result_ui.cpp"
#include "src/radar_ui.cpp"

static std::vector<std::string> texts;
static int stickerReads = 0;
static std::string stickerName;
static int galaxyCalls = 0;
static int galaxyX = -1, galaxyY = -1, galaxyW = -1, galaxyH = -1;
static int nameY = -1, scientificY = -1, authorityY = -1, footerY = -1;
static int nameX = -1, scientificX = -1, authorityX = -1;
static int footerLines = 0;
static int footerX = -1, footerTextWidth = 0;
static uint16_t nameBackground = 0;
static uint16_t nameColor = 0, scientificColor = 0, authorityColor = 0;
static std::vector<uint16_t> fontWeights;
static uint16_t currentFontWeight = 400;
static uint16_t footerWeight = 0;
static int statusX = -1, statusY = -1;
static uint16_t statusWeight = 0;
static int smallTitleX = -1, smallTitleY = -1, birdnetLabelX = -1, birdnetLabelY = -1;
static int modelLabelX = -1, modelLabelY = -1, confLabelX = -1, confLabelY = -1;
static uint16_t smallTitleWeight = 0, modelLabelWeight = 0, confLabelWeight = 0;
static uint16_t birdnetLabelWeight = 0, confidenceWeight = 0;
static uint8_t smallTitleSize = 0;
static int confidenceX = -1, confidenceY = -1, confidenceDraws = 0;
static std::string confidenceText;
static bool footerTooWide = false;

int uiTextWidth(const char* text, uint8_t size) {
    if (strstr(text, "FAIL")) return 0;
    int codepoints = 0;
    for (const uint8_t* p = (const uint8_t*)text; *p; p++) {
        if ((*p & 0xC0) != 0x80) codepoints++;
    }
    return codepoints * 6 * size;
}
void uiDrawText(int16_t x, int16_t y, uint8_t size, uint16_t color, uint16_t bg, const char* text) {
    texts.emplace_back(text);
    if (!strcmp(text, "暗绿绣眼鸟")) { nameX = x; nameY = y; nameBackground = bg; nameColor = color; }
    else if (!strcmp(text, "Zosterops simplex")) { scientificX = x; scientificY = y; scientificColor = color; }
    else if (!strcmp(text, "Swinhoe, 1861")) { authorityX = x; authorityY = y; authorityColor = color; }
    else if (!strcmp(text, "小鸟雷达")) {
        smallTitleX = x; smallTitleY = y; smallTitleWeight = currentFontWeight;
        smallTitleSize = size;
    }
    else if (!strcmp(text, "MODEL")) {
        modelLabelX = x; modelLabelY = y; modelLabelWeight = currentFontWeight;
    }
    else if (!strcmp(text, "CONF")) {
        confLabelX = x; confLabelY = y; confLabelWeight = currentFontWeight;
    }
    else if (!strcmp(text, "BirdNET")) {
        birdnetLabelX = x; birdnetLabelY = y; birdnetLabelWeight = currentFontWeight;
    }
    else if (!strcmp(text, "AI")) { statusX = x; statusY = y; statusWeight = currentFontWeight; }
    else if (!strcmp(text, "72%") || !strcmp(text, "83%")) {
        confidenceX = x;
        confidenceY = y;
        confidenceText = text;
        confidenceWeight = currentFontWeight;
        confidenceDraws++;
    }
    else if (strstr(text, "BirdNET 置信度")) {
        footerWeight = currentFontWeight;
        footerX = x;
        footerY = y;
        footerLines++;
        footerTextWidth = uiTextWidth(text, size);
        if (footerTextWidth > 232) footerTooWide = true;
    }
}
bool chineseTextReady() { return true; }
bool chineseTextSetWeight(uint16_t weight) {
    currentFontWeight = weight;
    fontWeights.push_back(weight);
    return true;
}
void chineseTextDrawBuffer(uint16_t* pixels, int bufferWidth, int, int16_t x, int16_t y,
                           uint8_t size, uint16_t fg, uint16_t bg, const char* text) {
    uiDrawText(x, y, size, fg, bg, text);
    if (strstr(text, "BirdNET 置信度")) {
        for (int row = 6; row < 29; row++) {
            for (int col = 0; col < 4; col++) pixels[(y + row) * bufferWidth + x + col] = fg;
        }
    }
}
bool cacheReadSticker(const char* scientificName, uint16_t* output, size_t pixels) {
    stickerName = scientificName;
    stickerReads++;
    for (size_t i = 0; i < pixels; i++) output[i] = (uint16_t)i;
    return true;
}
void galaxyInit(int x, int y, int w, int h) {
    galaxyCalls++;
    galaxyX = x; galaxyY = y; galaxyW = w; galaxyH = h;
}
void galaxyReset() {}
void galaxyFrame() {}
bool sdCardMounted() { return false; }

static int failures = 0;
static void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        failures++;
    }
}
static bool hasText(const char* wanted) {
    for (const auto& text : texts) if (text.find(wanted) != std::string::npos) return true;
    return false;
}
static bool hasBuiltIn(const char* wanted) {
    for (const auto& text : builtInTexts) if (text == wanted) return true;
    return false;
}
static bool builtInAt(const char* wanted, int& x, int& y, int& size) {
    for (size_t i = 0; i < builtInTexts.size(); i++) {
        if (builtInTexts[i] == wanted) {
            x = builtInX[i];
            y = builtInY[i];
            size = builtInSize[i];
            return true;
        }
    }
    return false;
}
static CacheEntry swinhoe() {
    CacheEntry entry{};
    strcpy(entry.zh, "暗绿绣眼鸟");
    strcpy(entry.en, "Zosterops simplex");
    strcpy(entry.scientific, "Zosterops simplex");
    strcpy(entry.authority, "Swinhoe, 1861");
    strcpy(entry.length, "约11厘米");
    strcpy(entry.mass, "约11克");
    strcpy(entry.months, "4月、10–12月记录最多（北半球）");
    strcpy(entry.places, "中国、美国、新加坡记录较多");
    strcpy(entry.stickerCredit, "Bird Album / huashu-bird-sticker, CC BY 4.0");
    strcpy(entry.dataCredit, "eBird（经GBIF），CC BY 4.0；AVONET；Bird Album");
    entry.speciesIndex = 114;
    entry.hasSticker = true;
    return entry;
}

int main() {
    CacheEntry entry = swinhoe();
    resultUiDraw(entry, 0.91f);
    expect(RESULT_HEADER_H == 108, "result header fits the 240 px panel");
    expect(RESULT_STICKER_SIZE == 72 && RESULT_STICKER_X == 160 && RESULT_STICKER_Y == 16,
           "the sticker sits in the header's right side");
    expect(RESULT_ANIMATION_X == 1 && RESULT_ANIMATION_Y == 124
           && RESULT_ANIMATION_W == 238 && RESULT_ANIMATION_H == 68,
           "animation keeps 1px clearance at both screen edges");
    expect(nameY == 10 && scientificY == 46 && authorityY == 70,
           "header lines stack beside the sticker");
    expect(RESULT_LEFT_WIDTH == 148 && nameX == 8 && scientificX == 8 && authorityX == 8,
           "header lines keep a gap before the sticker");
    expect(nameColor == RGB565_WHITE
           && scientificColor == rgb565(208, 236, 240)
           && authorityColor == rgb565(208, 236, 240),
           "both metadata lines use pale blue-gray instead of any yellow");
    expect(fontWeights.size() == 4 && fontWeights[0] == 600 && fontWeights[1] == 400
           && fontWeights[2] == 600 && fontWeights[3] == 400,
           "header and footer are emboldened before restoring regular weight");
    expect(hasText("BirdNET 置信度 91%") && !hasText("已缓存") && !hasText("GPIO18 返回"),
           "footer contains only the Chinese BirdNET confidence without cache or return hints");
    expect(!hasText("花叔") && !hasText("CC BY"),
           "full attribution stays in README and TF metadata instead of crowding the result footer");
    expect(footerLines == 1 && !footerTooWide,
           "the concise confidence uses one footer line that fits the screen");
    expect(footerWeight == 600 && currentFontWeight == 400,
           "the BirdNET confidence footer is bold and restores regular weight");
    expect(s_display.footerBitmaps == 1,
           "Chinese footer is pushed once as a bounded full-width buffer");
    expect(s_display.stickerBorderCalls == 0, "sticker has no surrounding frame");
    expect(s_display.headerRule == 4 && s_display.headerRuleColor == 0xFD20,
           "header divider is a 4px upstream-orange rule");
    expect(s_display.animationBorder == 4 && s_display.animationColor == rgb565(32, 200, 208),
           "animation uses the reference image's bright cyan border");
    expect(s_display.footerBitmapY == 200, "40px footer buffer centers size-2 text below the animation");
    expect(footerX == (240 - footerTextWidth) / 2, "size-2 footer text is centered by measured width");
    expect(s_display.footerPixels[4 * 240 + footerX] == 0xFFFF
           && s_display.footerPixels[3 * 240 + footerX] == rgb565(12, 40, 72),
           "unscaled size-2 text sits 4px above the centered position");
    expect(s_display.screenColor == rgb565(12, 40, 72)
           && s_display.headerColor == rgb565(24, 132, 156),
           "page and header use the reference navy and bright cyan backgrounds");
    expect(nameBackground == rgb565(24, 132, 156),
           "header text keeps the bright cyan background instead of drawing dark boxes");
    expect(stickerReads == 1 && s_display.bitmapCalls >= 1, "cached sticker is read and drawn");
    expect(s_display.bitmapX == 160 && s_display.bitmapY == 16
           && s_display.bitmapW == 72 && s_display.bitmapH == 72,
           "sticker is scaled into the header-right rectangle");
    expect(s_display.bitmapPixels.size() == 72 * 72
           && s_display.bitmapPixels[36 * 72 + 36] == 112 * 224 + 112,
           "224-to-72 scaling uses the intended nearest source pixel");
    expect(s_display.bitmapPixels[0] == rgb565(24, 132, 156),
           "black sticker background becomes the same bright cyan as the header");
    expect(galaxyCalls == 1 && galaxyX == 5 && galaxyY == 128 && galaxyW == 230 && galaxyH == 60,
           "galaxy fits inside the 1px-inset panel and its 4px border");
    expect(hasText("暗绿绣眼鸟") && hasText("Zosterops simplex") && hasText("Swinhoe, 1861"),
           "Chinese name, scientific name and authority are visible");
    expect(!hasText("约11厘米") && !hasText("约11克")
           && !hasText("4月、10–12月") && !hasText("中国、美国、新加坡"),
           "crowded dimension, month and place columns are removed");
    expect(!hasText("上一只") && !hasText("下一只") && !hasText("模式"), "bottom buttons are removed");

    texts.clear();
    const char* longName = "Pseudopodoces humilis with a deliberately very long scientific name that cannot fit";
    TextFitResult longFit = resultUiText(12, 52, 224, 28, longName, 2, 1, RGB565_WHITE);
    expect(longFit != TextFitResult::FAILED, "long scientific name has a visible bounded fallback");
    for (const auto& text : texts) {
        expect(uiTextWidth(text.c_str(), 1) <= 224, "fitted text never exceeds its field rectangle");
    }
    texts.clear();
    TextFitResult missingFit = resultUiText(12, 52, 224, 28, "", 2, 1, RGB565_WHITE);
    expect(missingFit == TextFitResult::MISSING && hasText("暂无资料"), "missing metadata is visibly marked");
    texts.clear();
    TextFitResult failedFit = resultUiText(12, 52, 224, 28, "FAIL", 2, 1, RGB565_WHITE);
    expect(failedFit == TextFitResult::FAILED && Serial.messages > 0,
           "text measurement failure is returned to the caller and logged");

    texts.clear();
    galaxyCalls = 0;
    stickerReads = 0;
    entry.hasSticker = false;
    entry.speciesIndex = -1;
    resultUiDraw(entry, 0.88f);
    expect(galaxyCalls == 0 && hasText("暂无合成音"), "unsupported synthesis has an explicit empty state");
    expect(hasText("暂无贴纸"), "missing sticker has an explicit empty state");

    texts.clear();
    galaxyCalls = 0;
    entry.speciesIndex = 999999;
    resultUiDraw(entry, 0.91f);
    expect(galaxyCalls == 0 && hasText("暂无合成音"),
           "out-of-range species must degrade instead of initializing a black animation panel");

    texts.clear();
    stickerReads = 0;
    stickerName.clear();
    strcpy(entry.zh, "远东山雀");
    strcpy(entry.scientific, "Parus cinereus");
    strcpy(entry.matchScientific, "Parus minor");
    strcpy(entry.authority, "Vieillot, 1818");
    entry.hasSticker = true;
    entry.speciesIndex = 0;
    resultUiDraw(entry, 0.91f);
    expect(stickerReads == 1 && stickerName == "Parus minor",
           "sticker reads use the original BirdNET cache key instead of the display alias");

    texts.clear();
    canvasFlushes = 0;
    radarLineCalls = 0;
    radarCircleCalls = 0;
    radarLineColors.clear();
    RadarState radar{RadarPhase::AI, 2, 5, 0.72f, 42};
    radarUiDraw(radar);
    expect(s_display.screenColor == rgb565(4, 10, 28),
           "radar page uses the reference deep navy background");
    expect(canvasW == 168 && canvasH == 168 && canvasX == 36 && canvasY == 36,
           "radar uses a bounded off-screen canvas");
    expect(radarCircleCalls == 15 && radarFilledCircleCalls == 0 && radarTriangleCalls == 0,
           "radar has no bird or plane target icon, only the three grid rings");
    std::cout << "radar line calls: " << radarLineCalls << "\n";
    expect(radarLineCalls == 280, "cross, ticks and sweep keep their widths after removing the plane chevron");
    bool gridGreen = false, tickGreen = false, sweepGreen = false;
    for (uint16_t color : radarLineColors) {
        if (color == rgb565(38, 170, 74)) gridGreen = true;
        if (color == rgb565(190, 230, 205)) tickGreen = true;
        if (color == rgb565(40, 255, 170)) sweepGreen = true;
    }
    expect(gridGreen && tickGreen && sweepGreen,
           "grid, tick and sweep colors match esp32-radar fluorescent greens");
    expect(radarCardinals.size() == 4
           && radarCardinals[0] == "N" && radarCardinals[1] == "E"
           && radarCardinals[2] == "S" && radarCardinals[3] == "W",
           "radar shows N, E, S and W around the outer ring");
    if (radarCardinals.size() == 4) {
        expect(cardinalX[0] == 114 && cardinalY[0] == 18
               && cardinalX[1] == 204 && cardinalY[1] == 112
               && cardinalX[2] == 114 && cardinalY[2] == 204
               && cardinalX[3] == 24 && cardinalY[3] == 112,
               "cardinal letters sit completely outside the radar rings");
        expect(cardinalSize[0] == 2 && cardinalSize[1] == 2
               && cardinalSize[2] == 2 && cardinalSize[3] == 2
               && cardinalForeground[0] == rgb565(190, 230, 205)
               && cardinalForeground[1] == rgb565(190, 230, 205)
               && cardinalForeground[2] == rgb565(190, 230, 205)
               && cardinalForeground[3] == rgb565(190, 230, 205)
               && cardinalTransparent[0] && cardinalTransparent[1]
               && cardinalTransparent[2] && cardinalTransparent[3],
               "size-2 cardinal letters stay outside the rings with transparent backgrounds");
    }
    std::cout << "grid canvas: " << s_gridCanvas
              << ", flushes: " << canvasFlushes
              << ", transparent calls: " << (s_gridCanvas ? s_gridCanvas->transparentBitmaps : 0)
              << ", first color: " << (radarLineColors.empty() ? 0 : radarLineColors[0]) << "\n";
    expect(radarLineColors.size() == 280
           && radarLineColors[0] != rgb565(38, 170, 74)
           && radarLineColors[242] == rgb565(38, 170, 74),
           "afterglow is drawn first and the fluorescent grid is restored above it");
    expect(canvasFlushes == 1 && s_canvas->canvasBackground == ((0 << 11) | (2 << 5) | 3)
           && s_gridCanvas && s_gridCanvas->canvasBackground == rgb565(4, 10, 28)
           && s_display.screenColor == rgb565(4, 10, 28)
           && s_display.radarSpans == 0,
           "afterglow composites into the grid canvas before one final flush");
    PsramCanvas expectedGrid(168, 168, 36, 36);
    drawGridAndTarget(&expectedGrid, radar);
    bool lightestChannels = true;
    for (int i = 0; i < 168 * 168; i++) {
        const uint16_t glow = s_canvas->getFramebuffer()[i];
        const uint16_t base = expectedGrid.getFramebuffer()[i];
        const uint16_t red = ((glow >> 11) & 0x1F) > ((base >> 11) & 0x1F)
            ? ((glow >> 11) & 0x1F) : ((base >> 11) & 0x1F);
        const uint16_t green = ((glow >> 5) & 0x3F) > ((base >> 5) & 0x3F)
            ? ((glow >> 5) & 0x3F) : ((base >> 5) & 0x3F);
        const uint16_t blue = (glow & 0x1F) > (base & 0x1F) ? (glow & 0x1F) : (base & 0x1F);
        const uint16_t wanted = glow == ((0 << 11) | (2 << 5) | 3)
            ? base : (red << 11) | (green << 5) | blue;
        if (s_gridCanvas->getFramebuffer()[i] != wanted) {
            std::cout << "dark afterglow covers grid at pixel " << i
                      << ", glow=" << glow << ", base=" << base
                      << ", actual=" << s_gridCanvas->getFramebuffer()[i]
                      << ", wanted=" << wanted << "\n";
            lightestChannels = false;
            break;
        }
    }
    expect(lightestChannels,
           "zero and dim afterglow pixels cannot darken the radar background or grid");
    expect(builtInStatus == "AI" && hasBuiltIn("PERCH")
           && hasBuiltIn("TGT") && hasBuiltIn("01") && hasBuiltIn("SIG") && hasBuiltIn("72%")
           && !hasBuiltIn("SCAN") && !hasBuiltIn("10s") && !hasText("小鸟雷达")
           && !hasBuiltIn("MODEL") && !hasBuiltIn("BirdNET")
           && !hasBuiltIn("CONF") && !hasText("W2/5") && !hasText("MAX 72%")
           && !hasText("GPIO18 开始") && !hasText("听声识鸟"),
           "radar uses PERCH with authentic TGT and SIG instruments without product/debug labels");
    int labelX = -1, labelY = -1, labelSize = 0;
    expect(builtInAt("PERCH", labelX, labelY, labelSize)
           && labelX == 4 && labelY == 2 && labelSize == 2,
           "PERCH uses the built-in size-2 font and aligns with the top-right status");
    expect(builtInAt("TGT", labelX, labelY, labelSize)
           && labelX == 4 && labelY == 206 && labelSize == 1
           && builtInAt("01", labelX, labelY, labelSize)
           && labelX == 4 && labelY == 220 && labelSize == 2,
           "TGT and the target count use built-in fonts at the lower-left");
    expect(builtInAt("SIG", labelX, labelY, labelSize)
           && labelY == 206 && labelSize == 1 && labelX + 3 * 6 * 1 == 236,
           "SIG uses the built-in font and right-aligns inside the margin");
    expect(builtInAt("72%", labelX, labelY, labelSize)
           && labelY == 220 && labelSize == 2 && labelX + 3 * 6 * 2 == 236,
           "live signal confidence uses the built-in size-2 font and right-aligns");
    expect(builtInStatus == "AI" && builtInStatusSize == 2 && builtInStatusY == 2
           && builtInStatusColor == rgb565(255, 80, 70)
           && builtInStatusX + 2 * 6 * 2 == 236 && builtInStatusHasBackground
           && currentFontWeight == 400 && fontWeights.size() >= 2
           && fontWeights[fontWeights.size() - 2] == 600 && fontWeights.back() == 400,
           "top-right phase uses the upright built-in bold font inside the 24px margin");
    expect(s_display.statusClears == 1 && s_display.confidenceClearY == 218,
           "old phase and confidence pixels are cleared without touching captions or the radar canvas");
    RadarState recording{RadarPhase::REC, 1, 5, 0.0f, 1};
    radarUiDraw(recording);
    expect(builtInStatus == "REC" && builtInStatusColor == rgb565(70, 230, 130),
           "REC is green to distinguish microphone capture from the red AI phase");
    RadarState upload{RadarPhase::TX, 1, 5, 0.0f, 2};
    radarUiDraw(upload);
    expect(builtInStatus == "TX" && builtInStatusColor == rgb565(240, 190, 60)
           && builtInStatusSize == 2 && builtInStatusY == 2
           && builtInStatusX + 2 * 6 * 2 == 236 && builtInStatusHasBackground,
           "TX is amber and keeps the upright built-in font, position and right alignment");
    expect(!hasText("FLIGHT") && !hasText("AIRPORT") && !hasText("RUNWAY"),
           "radar contains no plane-specific labels");

    const uint16_t before = rgb565(40, 255, 170);
    s_canvas->getFramebuffer()[0] = before;
    RadarState next{RadarPhase::AI, 2, 5, 0.83f, 43};
    radarUiDraw(next);
    expect(builtInAt("83%", labelX, labelY, labelSize)
           && labelY == 220 && labelSize == 2 && labelX + 3 * 6 * 2 == 236,
           "a new BirdNET result immediately refreshes the built-in right-bottom confidence");
    const uint16_t after = s_canvas->getFramebuffer()[0];
    const uint16_t background = (0 << 11) | (2 << 5) | 3;
    auto decay = [](int value, int floor) { return value > floor + 2 ? value - 2 : floor; };
    expect(((after >> 11) & 0x1F) == decay((before >> 11) & 0x1F, (background >> 11) & 0x1F)
           && ((after >> 5) & 0x3F) == decay((before >> 5) & 0x3F, (background >> 5) & 0x3F)
           && (after & 0x1F) == decay(before & 0x1F, background & 0x1F),
           "10fps radar preserves the previous sweep and fades it slowly by two levels per frame");

    RadarState full{RadarPhase::AI, 2, 5, 1.0f, 44};
    radarUiDraw(full);
    expect(builtInAt("100%", labelX, labelY, labelSize)
           && labelY == 220 && labelSize == 2 && labelX + 4 * 6 * 2 == 236,
           "100 percent signal fits completely inside the right-bottom safe area");

    radarUiReset();
    RadarState empty{RadarPhase::STBY, 0, 5, 0.0f, 0};
    radarUiDraw(empty);
    expect(builtInAt("00", labelX, labelY, labelSize)
           && labelX == 4 && labelY == 220 && labelSize == 2
           && builtInAt("00%", labelX, labelY, labelSize)
           && labelY == 220 && labelSize == 2 && labelX + 3 * 6 * 2 == 236,
           "an empty scan shows TGT 00 and SIG 00% without inventing a target");

    if (failures == 0) std::cout << "BirdNET UI checks passed\n";
    return failures == 0 ? 0 : 1;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix="birdnet-ui-test-") as tmp:
        tmp_path = pathlib.Path(tmp)
        (tmp_path / "Arduino.h").write_text(ARDUINO_STUB, encoding="utf-8")
        (tmp_path / "esp_heap_caps.h").write_text(HEAP_STUB, encoding="utf-8")
        (tmp_path / "display.h").write_text(DISPLAY_STUB, encoding="utf-8")
        source = tmp_path / "test.cpp"
        source.write_text(TEST_SOURCE, encoding="utf-8")
        binary = tmp_path / "test"
        subprocess.run([
            "c++", "-std=c++17", "-I", str(tmp_path), "-I", str(ROOT / "include"),
            "-I", str(ROOT), str(source), "-o", str(binary)
        ], check=True)
        subprocess.run([str(binary)], cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
