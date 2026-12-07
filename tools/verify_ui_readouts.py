#!/usr/bin/env python3
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]

DISPLAY_STUB = r'''
#pragma once
#include <cstdint>
#include <cstdio>

class FakeDisplay {
public:
    int fillRectCalls = 0;
    int bitmapCalls = 0;
    int bitmapX = -1;
    int bitmapY = -1;
    int bitmapW = -1;
    int bitmapH = -1;
    int width() const { return 480; }
    int height() const { return 480; }
    void fillRect(int, int, int, int, uint16_t) { fillRectCalls++; }
    void fillScreen(uint16_t) {}
    void drawRect(int, int, int, int, uint16_t) {}
    void drawPixel(int, int, uint16_t) {}
    void setTextWrap(bool) {}
    void setTextSize(uint8_t) {}
    void setTextColor(uint16_t, uint16_t) {}
    void setCursor(int, int) {}
    void print(const char*) {}
    void draw16bitRGBBitmap(int16_t x, int16_t y, uint16_t*, int16_t w, int16_t h) {
        bitmapCalls++;
        bitmapX = x;
        bitmapY = y;
        bitmapW = w;
        bitmapH = h;
    }
};

FakeDisplay& displayGfx();

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}
'''

HEAP_STUB = r'''
#pragma once
#include <cstddef>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
'''

TEST_SOURCE = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#define LYREBIRD_UI_GALAXY 1
class FakeSerial {
public:
    template <typename... Args> void println(Args...) {}
    template <typename... Args> void printf(Args...) {}
};
static FakeSerial Serial;
#include "src/ui.cpp"

static FakeDisplay s_display;
FakeDisplay& displayGfx() { return s_display; }

static std::vector<std::string> s_texts;
static std::vector<int> s_textX;
static std::vector<int> s_textY;
static std::vector<int> s_textSize;
static float s_load = 0.0f;
static float s_volume = 0.0f;
static int s_voices = 0;
static bool s_chineseReady = true;
static bool s_allBirds = true;
static int s_species = 0;

bool chineseTextReady() { return s_chineseReady; }
int chineseTextWidth(const char* text, uint8_t size) {
    int codepoints = 0;
    for (const uint8_t* p = (const uint8_t*)text; *p; p++) {
        if ((*p & 0xC0) != 0x80) codepoints++;
    }
    return codepoints * 12 * size;
}
void chineseTextDrawBuffer(uint16_t*, int, int, int16_t x, int16_t y, uint8_t size,
                           uint16_t, uint16_t, const char* text) {
    s_textX.push_back(x);
    s_textY.push_back(y);
    s_textSize.push_back(size);
    s_texts.emplace_back(text);
}
void chineseTextDraw(int16_t x, int16_t y, uint8_t size, uint16_t, uint16_t, const char* text) {
    s_textX.push_back(x);
    s_textY.push_back(y);
    s_textSize.push_back(size);
    s_texts.emplace_back(text);
}

float audioGetLoad() { return s_load; }
float audioGetVolume() { return s_volume; }
int syrinxActiveVoices() { return s_voices; }
int syrinxSnapshot(SyrinxVoiceInfo*, int) { return 0; }

bool chorusAllBirds() { return s_allBirds; }
bool chorusEnabled() { return true; }
ChorusMode chorusMode() { return MODE_CHORUS; }
const char* chorusLabel() {
    if (s_species == 969) return "Three English aliases that must not be shown";
    return "Japanese great tit";
}
int chorusSpecies() { return s_species; }
int chorusRosterSize() { return 24; }
int chorusSlot() { return 0; }
int chorusSlotCount() { return 2424; }

void galaxyInit(int, int, int, int) {}
void galaxyReset() {}
void galaxyFrame() {}

static int failures = 0;
static void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << "\n";
        failures++;
    }
}

int main() {
    uiInit();
    s_display.fillRectCalls = 0;
    s_texts.clear();
    s_textX.clear();
    s_textY.clear();
    drawRightColumn(12, 2, C_TEXT, C_HEAD, "音量  0%");
    const int expectedX = SCR_W - 12 - chineseTextWidth("音量  0%", 2);
    expect(!s_textX.empty() && s_textX.back() == expectedX,
           "right column uses the measured text width and a 12 px right margin");
    expect(s_display.fillRectCalls == 0,
           "right column does not erase a rectangle before drawing text");

    s_texts.clear();
    s_textX.clear();
    s_textY.clear();
    s_display.bitmapCalls = 0;
    drawHead();
    expect(s_display.bitmapCalls == 1 && s_display.bitmapX == 0 && s_display.bitmapY == 0
           && s_display.bitmapW == 480 && s_display.bitmapH == 112,
           "header is pushed as one full-width bitmap");
    bool foundVolume = false;
    size_t volumeWidth = 0;
    for (size_t i = 0; i < s_texts.size(); i++) {
        const size_t label = s_texts[i].find("音量");
        if (label != std::string::npos) {
            foundVolume = true;
            volumeWidth = chineseTextWidth(s_texts[i].c_str(), 2);
            expect(s_texts[i].substr(label) == "音量  0%",
                   "volume has exactly two half-width spaces before the percentage");
            expect(s_textY[i] == 18, "volume sits below the main title");
        }
    }
    expect(foundVolume, "volume label is drawn");

    s_volume = 1.0f;
    s_texts.clear();
    drawHead();
    for (const auto& text : s_texts) {
        const size_t label = text.find("音量");
        if (label != std::string::npos) {
            expect(text.substr(label) == "音量  100%",
                   "three-digit volume keeps exactly two half-width spaces");
            expect(chineseTextWidth(text.c_str(), 2) == volumeWidth,
                   "volume bitmap width stays constant without padding the label gap");
        }
    }
    s_volume = 0.0f;

    s_display.fillRectCalls = 0;
    s_display.bitmapCalls = 0;
    s_texts.clear();
    s_textX.clear();
    s_textY.clear();
    s_voices = 1;
    s_load = 0.05f;
    s_headPixels[0] = 0x1234;
    s_headPixels[64 * 480 + 240] = 0x1234;
    s_headPixels[64 * 480 + 479] = 0x1234;
    drawReadouts();
    expect(s_texts.size() == 1, "DSP change redraws only the changing text");
    expect(s_headPixels[0] == 0x1234, "DSP update preserves the static header");
    expect(s_headPixels[64 * 480 + 240] == C_HEAD
           && s_headPixels[64 * 480 + 479] == C_HEAD,
           "DSP update clears its complete right-hand region");
    expect(s_display.bitmapCalls == 1 && s_display.bitmapW == 480 && s_display.bitmapH == 112,
           "DSP update pushes the complete header once");
    bool foundDsp = false;
    int dspX = -1;
    for (size_t i = 0; i < s_texts.size(); i++) {
        if (s_texts[i].find(" 聲    DSP") != std::string::npos) {
            foundDsp = true;
            dspX = s_textX[i];
            expect(s_texts[i].substr(s_texts[i].find("1/8")) == "1/8  聲    DSP  5%",
                   "voice count and DSP percentage use exactly two half-width gaps");
        }
    }
    expect(foundDsp, "updated DSP value is present in the full header refresh");
    expect(s_display.fillRectCalls == 0,
           "DSP update does not erase its background separately");
    expect(dspX >= 0 && dspX == SCR_W - 12 - chineseTextWidth(s_texts.back().c_str(), 2),
           "DSP is right aligned");
    const size_t dspWidth = chineseTextWidth(s_texts.back().c_str(), 2);
    const size_t firstTextCount = s_texts.size();

    s_load = 0.06f;
    drawReadouts();
    expect(s_texts.size() == firstTextCount * 2, "changed DSP refreshes the complete header again");
    expect(s_display.bitmapCalls == 2, "changed DSP value pushes the header once more");
    expect(chineseTextWidth(s_texts.back().c_str(), 2) == dspWidth,
           "DSP bitmap width stays constant without padding the value gaps");
    expect(s_display.fillRectCalls == 0,
           "changed DSP percentage still has no separate erase");
    drawReadouts();
    expect(s_texts.size() == firstTextCount * 2, "unchanged DSP value is not redrawn");
    expect(s_display.bitmapCalls == 2, "unchanged DSP value does not push the header");

    s_allBirds = false;
    s_species = 0;
    s_texts.clear();
    s_textSize.clear();
    drawHead();
    bool foundShortChineseName = false;
    for (size_t i = 0; i < s_texts.size(); i++) {
        if (s_texts[i] == "遠東山雀") {
            foundShortChineseName = true;
            expect(s_textSize[i] == 3, "a short Chinese bird name uses the large title size");
        }
        expect(s_texts[i] != "Japanese great tit",
               "the English bird name is not drawn while Chinese text is ready");
    }
    expect(foundShortChineseName, "the current species uses its mapped Chinese name");

    s_species = 2279;
    s_texts.clear();
    s_textSize.clear();
    drawHead();
    bool foundLongChineseName = false;
    for (size_t i = 0; i < s_texts.size(); i++) {
        if (s_texts[i] == "安地列斯黑頂擬黃鸝") {
            foundLongChineseName = true;
            expect(s_textSize[i] == 2,
                   "long Chinese names shrink to fit instead of byte truncation");
        }
    }
    expect(foundLongChineseName, "long Chinese names are drawn in full");

    s_display.bitmapCalls = 0;
    s_texts.clear();
    expect(BAR_Y == 382 && TOUCH_HIT_Y == 398,
           "bottom controls and touch targets leave a 2 px lower margin");
    expect(PLOT_W == 454 && PLOT_H == 232,
           "moving the controls up 1 px restores the previous galaxy height");
    drawBottomStrip();
    expect(s_display.bitmapCalls == 1 && s_display.bitmapX == 0 && s_display.bitmapY == 382
           && s_display.bitmapW == 480 && s_display.bitmapH == 96,
           "bottom controls are pushed as one full-width bitmap");
    expect(s_bottomPixels[8] == C_RULE && s_bottomPixels[SCR_W + 8] == C_RULE
           && s_bottomPixels[2 * SCR_W + 8] == C_BG,
           "the top border is exactly 2 px thick");
    expect(s_bottomPixels[(BAR_H - 1) * SCR_W + 8] == C_RULE
           && s_bottomPixels[(BAR_H - 2) * SCR_W + 8] == C_RULE
           && s_bottomPixels[(BAR_H - 3) * SCR_W + 8] == C_BG,
           "the bottom border is exactly 2 px thick");
    expect(s_bottomPixels[8 * SCR_W + 4] == C_RULE
           && s_bottomPixels[8 * SCR_W + 5] == C_RULE
           && s_bottomPixels[8 * SCR_W + 6] == C_BG,
           "the side border is exactly 2 px thick");
    expect(s_texts.size() == 6, "all three buttons have both text lines");

    if (failures == 0) std::cout << "all UI readout checks passed\n";
    return failures == 0 ? 0 : 1;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix="lyrebird-ui-test-") as tmp:
        tmp_path = pathlib.Path(tmp)
        (tmp_path / "display.h").write_text(DISPLAY_STUB, encoding="utf-8")
        (tmp_path / "esp_heap_caps.h").write_text(HEAP_STUB, encoding="utf-8")
        source = tmp_path / "test.cpp"
        source.write_text(TEST_SOURCE, encoding="utf-8")
        binary = tmp_path / "test"
        subprocess.run([
            "c++", "-std=c++17", "-I", str(tmp_path), "-I", str(ROOT / "include"),
            "-I", str(ROOT), str(source), "-o", str(binary)
        ], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
