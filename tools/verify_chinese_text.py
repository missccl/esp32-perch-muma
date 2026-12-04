#!/usr/bin/env python3
import os
import pathlib
import subprocess
import tempfile

from verify_ui_readouts import HEAP_STUB

ROOT = pathlib.Path(__file__).resolve().parents[1]

ARDUINO_STUB = r'''
#pragma once
#include <cstdint>
#include <cstddef>
class FakeSerial {
public:
    template <typename... Args> void printf(Args...) {}
    template <typename... Args> void print(Args...) {}
    template <typename... Args> void println(Args...) {}
};
static FakeSerial Serial;
static void delay(uint32_t) {}
constexpr int OUTPUT = 1;
constexpr int HIGH = 1;
constexpr int LOW = 0;
static void pinMode(int, int) {}
static void digitalWrite(int, int) {}
'''

SDFAT_STUB = r'''
#pragma once
#include <cstdint>
#include <cstddef>
#define O_READ 0
#define SD_SCK_MHZ(mhz) (mhz)
const int USER_SPI_BEGIN = 2;
const int DEDICATED_SPI = 1;
struct SdSpiConfig {
    SdSpiConfig(int, int, int, void*) {}
};
class FsFile {
public:
    FsFile() = default;
    explicit operator bool() const { return false; }
    bool seek(uint32_t) { return false; }
    int read(void*, size_t) { return 0; }
    void close() {}
    uint32_t fileSize() const { return 0; }
};
class FakeCard {
public:
    uint8_t errorCode() const { return 0; }
    uint8_t errorData() const { return 0; }
};
class SdFs {
public:
    bool begin(int, int) { return false; }
    template <typename Config>
    bool begin(const Config&) { return false; }
    void end() {}
    FsFile open(const char*, int) { return FsFile(); }
    bool exists(const char*) const { return false; }
    FakeCard* card() { return &card_; }
private:
    FakeCard card_;
};
'''

SPI_STUB = r'''
#pragma once
class SPIClass {
public:
    template <typename... Args> void begin(Args...) {}
};
static SPIClass SPI;
'''

BOARD_STUB = r'''
#pragma once
#include <cstdint>
namespace board {
constexpr int8_t SD_SCK = 17;
constexpr int8_t SD_MISO = 21;
constexpr int8_t SD_MOSI = 18;
constexpr int8_t SD_CS = 13;
constexpr int16_t LCD_WIDTH = 240;
constexpr int16_t LCD_HEIGHT = 240;
}
'''

DISPLAY_STUB = r'''
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
class FakeDisplay {
public:
    int bitmapCalls = 0;
    int footerCalls = 0;
    int16_t bitmapX = -1;
    int16_t bitmapY = -1;
    int16_t bitmapW = -1;
    int16_t bitmapH = -1;
    uint16_t* bitmapPixels = nullptr;
    uint16_t* footerPixels = nullptr;
    uint16_t screen[480 * 480] = {};
    void fillScreen(uint16_t color) {
        for (int i = 0; i < 480 * 480; i++) screen[i] = color;
    }
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
        for (int row = std::max(0, (int)y); row < std::min(480, (int)y + h); row++) {
            for (int col = std::max(0, (int)x); col < std::min(480, (int)x + w); col++) {
                screen[row * 480 + col] = color;
            }
        }
    }
    void draw16bitRGBBitmap(int16_t x, int16_t y, uint16_t* pixels, int16_t w, int16_t h) {
        bitmapCalls++;
        bitmapX = x;
        bitmapY = y;
        bitmapW = w;
        bitmapH = h;
        bitmapPixels = pixels;
        if (w == 240 && h == 40) {
            footerCalls++;
            footerPixels = pixels;
        }
        for (int row = 0; row < h; row++) {
            for (int col = 0; col < w; col++) {
                if (x + col >= 0 && x + col < 480 && y + row >= 0 && y + row < 480) {
                    screen[(y + row) * 480 + x + col] = pixels[row * w + col];
                }
            }
        }
    }
    void dump(const char* path) {
        FILE* file = fopen(path, "wb");
        if (!file) return;
        fprintf(file, "P6\n480 480\n255\n");
        for (uint16_t pixel : screen) {
            const uint8_t rgb[] = {(uint8_t)((pixel >> 11) << 3),
                                   (uint8_t)(((pixel >> 5) & 0x3F) << 2),
                                   (uint8_t)((pixel & 0x1F) << 3)};
            fwrite(rgb, 1, sizeof(rgb), file);
        }
        fclose(file);
    }
};
FakeDisplay& displayGfx();
constexpr uint16_t RGB565_BLACK = 0x0000;
constexpr uint16_t RGB565_WHITE = 0xFFFF;
constexpr uint16_t RGB565_YELLOW = 0xFD20;
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}
'''

TEST_SOURCE = r'''
#include "src/chinese_text.cpp"
#include "src/result_ui.cpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <vector>

static FakeDisplay s_display;
FakeDisplay& displayGfx() { return s_display; }
SdFs s_sdfat;
void sdLock() {}
void sdUnlock() {}
int uiTextWidth(const char* text, uint8_t size) { return chineseTextWidth(text, size); }
void uiDrawText(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg, const char* text) {
    chineseTextDraw(x, y, size, fg, bg, text);
}
bool cacheReadSticker(const char*, uint16_t* output, size_t pixels) {
    if (!getenv("PERCH_RESULT_PREVIEW")) return false;
    FILE* file = fopen(".superpowers/birdnet-cache/birds/Zosterops_simplex/sticker.rgb565", "rb");
    if (!file) return false;
    const size_t read = fread(output, sizeof(uint16_t), pixels, file);
    fclose(file);
    return read == pixels;
}
void galaxyInit(int, int, int, int) {}
void galaxyReset() {}

int main() {
    FT_Library library;
    FT_Face face;
    if (FT_Init_FreeType(&library) || FT_New_Face(library, "assets/fonts/NotoSansSC.ttf", 0, &face)) {
        std::cerr << "cannot initialize FreeType\n";
        return 2;
    }
    s_library = library;
    s_face = face;
    s_ready = true;

    chineseTextDrawBuffer(s_pixels, 480, 64, 12, 8, 2, 0xFFFF, 0x18E3, "标题");
    chineseTextDraw(20, 394, 2, 0xFFFF, 0x0000, "模式");
    if (s_display.bitmapCalls != 1 || s_display.bitmapX != 20 || s_display.bitmapY != 394) {
        std::cerr << "FAIL: direct text must render from a local buffer at the screen coordinates\n";
        return 1;
    }

    std::vector<uint16_t> expected(480 * 64, 0);
    chineseTextDrawBuffer(expected.data(), 480, 64, 0, 0, 2, 0xFFFF, 0x0000, "模式");
    for (int row = 0; row < s_display.bitmapH; row++) {
        for (int col = 0; col < s_display.bitmapW; col++) {
            const uint16_t actual = s_display.bitmapPixels[row * s_display.bitmapW + col];
            if (actual != expected[row * 480 + col]) {
                std::cerr << "FAIL: direct text rows are not packed at bitmap width; first mismatch at row "
                          << row << ", col " << col << "\n";
                return 1;
            }
        }
    }
    chineseTextDraw(40, 464, 1, 0xFFFF, 0x0000, "BirdNET 置信度 91%");
    std::vector<uint16_t> expectedSmall(480 * 64, 0);
    chineseTextDrawBuffer(expectedSmall.data(), 480, 64, 0, 0, 1, 0xFFFF, 0x0000,
                          "BirdNET 置信度 91%");
    for (int row = 0; row < s_display.bitmapH; row++) {
        for (int col = 0; col < s_display.bitmapW; col++) {
            const uint16_t actual = s_display.bitmapPixels[row * s_display.bitmapW + col];
            if (actual != expectedSmall[row * 480 + col]) {
                std::cerr << "FAIL: size-1 footer rows are not packed at bitmap width; first mismatch at row "
                          << row << ", col " << col << "\n";
                return 1;
            }
        }
    }

    CacheEntry entry{};
    strcpy(entry.zh, "暗绿绣眼鸟");
    strcpy(entry.scientific, "Zosterops simplex");
    strcpy(entry.authority, "Swinhoe, 1861");
    entry.speciesIndex = 114;
    entry.hasSticker = getenv("PERCH_RESULT_PREVIEW") != nullptr;
    resultUiDraw(entry, 0.91f);
    std::vector<std::pair<int, int>> headerLines;
    int lineStart = -1;
    for (int row = 0; row < RESULT_HEADER_H - 4; row++) {
        bool hasInk = false;
        for (int col = 0; col < RESULT_LEFT_WIDTH; col++) {
            if (s_display.screen[row * 480 + col] != rgb565(24, 132, 156)) {
                hasInk = true;
                break;
            }
        }
        if (hasInk && lineStart < 0) lineStart = row;
        if (!hasInk && lineStart >= 0) {
            headerLines.push_back({lineStart, row - 1});
            lineStart = -1;
        }
    }
    if (lineStart >= 0) headerLines.push_back({lineStart, RESULT_HEADER_H - 5});
    if (headerLines.size() != 3) {
        std::cerr << "FAIL: expected three separate visible header text lines, got "
                  << headerLines.size() << "\n";
        return 1;
    }
    const int firstGap = headerLines[1].first - headerLines[0].second - 1;
    const int secondGap = headerLines[2].first - headerLines[1].second - 1;
    std::cout << "header visible gaps: " << firstGap << "px and " << secondGap << "px\n";
    if (firstGap < 0 || secondGap < 0 || std::abs(firstGap - secondGap) > 1) {
        std::cerr << "FAIL: visible header gaps must match within 1px\n";
        return 1;
    }
    const int textCenterTwice = headerLines.front().first + headerLines.back().second;
    const int stickerCenterTwice = 2 * RESULT_STICKER_Y + RESULT_STICKER_SIZE - 1;
    std::cout << "text/sticker centers: " << textCenterTwice / 2.0 << " / "
              << stickerCenterTwice / 2.0 << "\n";
    if (std::abs(textCenterTwice - stickerCenterTwice) > 1) {
        std::cerr << "FAIL: visible text block is not vertically centered with the sticker\n";
        return 1;
    }
    if (s_display.footerCalls != 1 || !s_display.footerPixels) {
        std::cerr << "FAIL: result footer must be rendered into the real 40px font buffer\n";
        return 1;
    }
    const uint16_t background = rgb565(12, 40, 72);
    int firstVisible = 40;
    int lastVisible = -1;
    for (int row = 0; row < 40; row++) {
        for (int col = 0; col < 240; col++) {
            if (s_display.footerPixels[row * 240 + col] == background) continue;
            firstVisible = std::min(firstVisible, row);
            lastVisible = std::max(lastVisible, row);
            break;
        }
    }
    std::cout << "footer visible rows: " << firstVisible << ".." << lastVisible
              << ", target center: 15.5px\n";
    if (firstVisible > lastVisible) {
        std::cerr << "FAIL: 40px footer buffer contains no rendered glyph\n";
        return 1;
    }
    const int centerError = firstVisible + lastVisible - 31;
    if (centerError < -1 || centerError > 1) {
        std::cerr << "FAIL: visible footer glyph bounds are not vertically centered\n";
        return 1;
    }
    if (const char* preview = getenv("PERCH_RESULT_PREVIEW")) s_display.dump(preview);

    std::vector<uint16_t> actualTitle(284 * 80);
    for (int row = 0; row < 80; row++) {
        for (int col = 0; col < 284; col++) {
            actualTitle[row * 284 + col] = s_display.screen[row * 480 + col];
        }
    }
    if (!chineseTextSetWeight(600)) {
        std::cerr << "FAIL: the target-compatible 600 embolden path must be available\n";
        return 1;
    }
    chineseTextDraw(8, 10, 2, RGB565_WHITE, rgb565(24, 132, 156), "暗绿绣眼鸟");
    for (int row = 0; row < s_display.bitmapH; row++) {
        for (int col = 0; col < s_display.bitmapW; col++) {
            const uint16_t expected = s_display.bitmapPixels[row * s_display.bitmapW + col];
            if (actualTitle[(10 + row) * 284 + 8 + col] != expected) {
                std::cerr << "FAIL: Chinese title is not the real white SemiBold 600 glyph at row "
                          << row << ", col " << col << "\n";
                return 1;
            }
        }
    }
    chineseTextSetWeight(600);
    const int authorityWidth = chineseTextWidth("Swinhoe, 1861", 2);
    chineseTextDraw(12, 128, 2, RGB565_WHITE, rgb565(24, 132, 156), "Swinhoe, 1861");
    int authorityLastInk = -1;
    for (int row = 0; row < s_display.bitmapH; row++) {
        for (int col = 0; col < s_display.bitmapW; col++) {
            if (s_display.bitmapPixels[row * s_display.bitmapW + col] != rgb565(24, 132, 156)) {
                authorityLastInk = std::max(authorityLastInk, col);
            }
        }
    }
    std::cout << "authority measured width=" << authorityWidth
              << ", bitmap=" << s_display.bitmapW << "x" << s_display.bitmapH
              << ", last ink=" << authorityLastInk << "\n";
    FT_Set_Pixel_Sizes(s_face, 0, fontPixels(2));
    const char* authorityText = "Swinhoe, 1861";
    int authorityPen = 0;
    while (*authorityText) {
        const uint32_t codepoint = nextCodepoint(authorityText);
        FT_Load_Char(s_face, codepoint, FT_LOAD_RENDER);
        FT_GlyphSlot_Embolden(s_face->glyph);
        authorityPen += s_face->glyph->advance.x >> 6;
    }
    if (authorityWidth < authorityPen || authorityLastInk < 150) {
        std::cerr << "FAIL: bold text measurement clips the final glyph; advance sum=" << authorityPen
                  << ", measured=" << authorityWidth << ", last ink=" << authorityLastInk << "\n";
        return 1;
    }
    chineseTextSetWeight(600);
    const uint16_t radarBackground = rgb565(4, 10, 28);
    chineseTextDraw(24, 16, 2, RGB565_YELLOW, radarBackground, "小鸟雷达");
    int radarTitleFirstInk = -1;
    int radarTitleLastInk = -1;
    for (int row = 0; row < s_display.bitmapH; row++) {
        for (int col = 0; col < s_display.bitmapW; col++) {
            if (s_display.bitmapPixels[row * s_display.bitmapW + col] != radarBackground) {
                if (radarTitleFirstInk < 0) radarTitleFirstInk = row;
                radarTitleLastInk = std::max(radarTitleLastInk, row);
            }
        }
    }
    std::cout << "radar title size-2 visible rows=" << 16 + radarTitleFirstInk
              << ".." << 16 + radarTitleLastInk << ", built-in status rows=24..47\n";
    // FreeType 2.13 rasterizes this size-2 title one pixel shorter than 2.12.
    if (16 + radarTitleFirstInk != 24 || (16 + radarTitleLastInk != 46 && 16 + radarTitleLastInk != 45)) {
        std::cerr << "FAIL: Chinese title must align with the built-in status above the radar canvas\n";
        return 1;
    }
    chineseTextSetWeight(400);
    if (chineseTextWidth("BirdNET 置信度 91%", 2) > 232) {
        std::cerr << "FAIL: concise BirdNET confidence exceeds the 240 px screen\n";
        return 1;
    }

    s_display.footerCalls = 0;
    entry.hasSticker = false;
    resultUiDraw(entry, 0.45f, "置信度不足 未播放");
    if (s_display.footerCalls != 1 || !s_display.footerPixels) {
        std::cerr << "FAIL: low-confidence status must remain in the size-2 footer buffer\n";
        return 1;
    }
    firstVisible = 40;
    lastVisible = -1;
    for (int row = 0; row < 40; row++) {
        for (int col = 0; col < 240; col++) {
            if (s_display.footerPixels[row * 240 + col] == background) continue;
            firstVisible = std::min(firstVisible, row);
            lastVisible = std::max(lastVisible, row);
            break;
        }
    }
    std::cout << "low-confidence footer visible rows: " << firstVisible << ".." << lastVisible
              << ", target center: 15.5px\n";
    const int lowCenterError = firstVisible + lastVisible - 31;
    if (firstVisible > lastVisible || lowCenterError < -1 || lowCenterError > 1) {
        std::cerr << "FAIL: low-confidence visible footer bounds are not vertically centered\n";
        return 1;
    }
    if (const char* preview = getenv("PERCH_LOW_PREVIEW")) s_display.dump(preview);
    std::cout << "Chinese text buffer checks passed\n";
    FT_Done_Face(face);
    FT_Done_FreeType(library);
    s_face = nullptr;
    s_library = nullptr;
    s_ready = false;
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix="lyrebird-font-test-") as tmp:
        tmp_path = pathlib.Path(tmp)
        (tmp_path / "Arduino.h").write_text(ARDUINO_STUB, encoding="utf-8")
        (tmp_path / "SdFat.h").write_text(SDFAT_STUB, encoding="utf-8")
        (tmp_path / "SPI.h").write_text(SPI_STUB, encoding="utf-8")
        (tmp_path / "board_config.h").write_text(BOARD_STUB, encoding="utf-8")
        (tmp_path / "display.h").write_text(DISPLAY_STUB, encoding="utf-8")
        (tmp_path / "esp_heap_caps.h").write_text(HEAP_STUB, encoding="utf-8")
        source = tmp_path / "test.cpp"
        source.write_text(TEST_SOURCE, encoding="utf-8")
        binary = tmp_path / "test"
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "freetype2"], text=True).split()
        subprocess.run([
            "c++", "-std=c++17", "-I", str(tmp_path), "-I", str(ROOT / "include"),
            "-I", str(ROOT), str(source), "-o", str(binary), *flags
        ], check=True)
        env = dict(os.environ)
        env["DYLD_FALLBACK_LIBRARY_PATH"] = "/opt/homebrew/lib"
        subprocess.run([str(binary)], cwd=ROOT, env=env, check=True)


if __name__ == "__main__":
    main()
