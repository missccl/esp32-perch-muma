// See ui.h.
#include "ui.h"

#include <math.h>
#include <esp_heap_caps.h>

#include "display.h"
#include <string.h>

#include "audio.h"
#include "bird_data.h"
#include "bird_names_zh.h"
#include "buttons.h"
#include "chinese_text.h"
#include "chorus.h"
#include "syrinx.h"

#if LYREBIRD_UI_GALAXY
#include "galaxy.h"
#endif

static_assert(SPECIES_ZH_COUNT == SPECIES_COUNT, "Chinese names must match the species table");

// ---- layout (480 x 480) ---------------------------------------------------
static int SCR_W = 480;
static int SCR_H = 480;

#define HEAD_H 112
static uint16_t s_headPixels[480 * HEAD_H];
static uint16_t* s_bottomPixels = nullptr;
#define NAME_Y 8
#define SUB_Y 64
#define VOL_Y HEAD_H
#define VOL_H 4
#define BAR_Y 382
#define BAR_H 96

#define BAND_X 12
#define GAP 16
#define BAND_Y (VOL_Y + VOL_H + GAP)
#define BAND_W 456
#define BAND_H (BAR_Y - GAP - BAND_Y)
#define PLOT_X (BAND_X + 1)
#define PLOT_Y (BAND_Y + 1)
#define PLOT_W (BAND_W - 2)
#define PLOT_H (BAND_H - 2)

#define SWEEP_STEP 2

// pitch axis: 250 Hz .. 10 kHz, log
#define F_LO 250.0f
#define F_SPAN 40.0f         // F_LO * F_SPAN = 10 kHz

static const uint16_t C_BG = 0x0000;
static const uint16_t C_HEAD = 0x18E3;   // slate, the header bar fill
static const uint16_t C_RULE = 0x39C7;   // frame / separator grey
static const uint16_t C_DIM = 0xFFFF;    // secondary text
static const uint16_t C_TEXT = 0xFFFF;
static const uint16_t C_ACCENT = 0xFD20; // orange
static const uint16_t C_GRID = 0x1082;   // octave marks inside the band

#if !LYREBIRD_UI_GALAXY
static int s_sweepX = 0;
static float s_logSpan = 0;
#endif

// ---- helpers ---------------------------------------------------------------

static uint16_t hsv565(float h, float s, float v) {
    h -= floorf(h);
    float i = floorf(h * 6.0f);
    float f = h * 6.0f - i;
    float p = v * (1.0f - s);
    float q = v * (1.0f - s * f);
    float t = v * (1.0f - s * (1.0f - f));
    float r, g, b;
    switch ((int)i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return rgb565((uint8_t)(r * 255.0f), (uint8_t)(g * 255.0f), (uint8_t)(b * 255.0f));
}

// See ui.h. Not static: src/galaxy.cpp lights a sounding species in the same
// colour the sweep would have drawn it.
uint16_t uiVoiceColor(uint8_t tag, float env, bool allBirds) {
    float hue, val;
    if (allBirds) {
        // Hue spans the roster *sample*, not the corpus: with thousands of
        // species, dividing by SPECIES_COUNT would collapse every bird on screen
        // into the same few degrees of red.
        int pairs = chorusRosterSize() / 2;
        hue = (float)(tag / 2) / (float)(pairs > 0 ? pairs : 1);
        val = (tag & 1) ? 0.78f : 1.0f;
    } else {
        hue = 0.06f + 0.21f * (float)(tag & 3);
        val = 1.0f;
    }
    float e = env <= 0.0f ? 0.0f : (env > 1.0f ? 1.0f : env);
    // perceptual-ish: a quiet tail should still register, so pull the curve up
    val *= 0.25f + 0.75f * sqrtf(e);
    return hsv565(hue, 0.85f, val);
}

#if !LYREBIRD_UI_GALAXY
static int yForF0(float f0) {
    if (f0 < F_LO) f0 = F_LO;
    float lg = logf(f0 / F_LO) / s_logSpan;
    if (lg < 0.0f) lg = 0.0f;
    else if (lg > 1.0f) lg = 1.0f;
    int y = PLOT_Y + PLOT_H - 1 - (int)(lg * (float)(PLOT_H - 1));
    return y;
}
#endif

static const char* fallbackText(const char* text) {
    if (chineseTextReady()) return text;
    struct Entry { const char* chinese; const char* english; };
    static const Entry entries[] = {
        {"群鳥合唱", "ALL BIRDS"},
        {"< 上一隻", "< BIRD"},
        {"模式", "MODE"},
        {"下一隻 >", "BIRD >"},
        {"長按減音", "hold vol-"},
        {"長按暫停", "hold pause"},
        {"長按恢復", "hold resume"},
        {"長按增音", "hold vol+"},
        {"已暫停 正在關機", "paused - powering off"},
        {"已暫停", "paused"},
        {"合唱", "chorus"},
        {"獨奏", "solo"},
    };
    for (const auto& entry : entries) {
        if (strcmp(text, entry.chinese) == 0) return entry.english;
    }
    return text;
}

int uiTextWidth(const char* text, uint8_t size) {
    if (chineseTextReady()) return chineseTextWidth(text, size);
    return (int)strlen(fallbackText(text)) * 6 * size;
}

void uiDrawText(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                const char* text) {
    if (chineseTextReady()) {
        chineseTextDraw(x, y, size, fg, bg, text);
        return;
    }
    displayGfx().setTextSize(size);
    displayGfx().setTextColor(fg, bg);
    displayGfx().setCursor(x, y);
    displayGfx().print(fallbackText(text));
}

static void flushHeader() {
#if LYREBIRD_DEBUG_TOUCH
    static uint32_t count = 0;
    const uint32_t started = millis();
#endif
    displayGfx().draw16bitRGBBitmap(0, 0, s_headPixels, SCR_W, HEAD_H);
#if LYREBIRD_DEBUG_TOUCH
    if (count++ < 20) Serial.printf("ui: header flush #%lu took %lu ms\n",
                                    (unsigned long)count, (unsigned long)(millis() - started));
#endif
}

static void drawHeaderText(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text) {
    if (chineseTextReady()) {
        chineseTextDrawBuffer(s_headPixels, SCR_W, HEAD_H, x, y, size, fg, bg, text);
        return;
    }
    uiDrawText(x, y, size, fg, bg, text);
}

static void drawRightColumn(int y, uint8_t size, uint16_t fg, uint16_t bg,
                            const char* text) {
    const int x = SCR_W - 12 - uiTextWidth(text, size);
    drawHeaderText(x, y, size, fg, bg, text);
}

// ---- chrome ----------------------------------------------------------------

// The two live figures, in the header's right-hand corner. Repaint only when the
// text changes. The text bitmap includes an opaque background and is pushed in one
// transfer, with no separate clear; fixed-width figures leave no stale tail.
//
// dsp is the one worth watching. Past ~90 % the render task is about to miss the
// DMA, which is what a crackle sounds like — worth seeing before hearing.
static void drawReadouts(bool force = false, bool flush = true) {
    const float load = audioGetLoad();
    int pct = (int)(load * 100.0f + 0.5f);
    if (pct > 999) pct = 999;
    char value[40];
    if (chineseTextReady()) {
        snprintf(value, sizeof(value), "%d/%d  聲    DSP  %d%%", syrinxActiveVoices(),
                 SYRINX_MAX_VOICES, pct);
    } else {
        snprintf(value, sizeof(value), "%d/%d  v dsp  %d%%", syrinxActiveVoices(),
                 SYRINX_MAX_VOICES, pct);
    }
    char buf[40];
    snprintf(buf, sizeof(buf), "%21s", value);
    static char previous[40] = {0};
    if (!force && strcmp(buf, previous) == 0) return;
    if (chineseTextReady()) {
        for (int y = SUB_Y; y < HEAD_H; y++) {
            for (int x = 240; x < SCR_W; x++) s_headPixels[y * SCR_W + x] = C_HEAD;
        }
    }
    strlcpy(previous, buf, sizeof(previous));
    drawRightColumn(SUB_Y, 2, load > 0.9f ? C_ACCENT : C_DIM, C_HEAD, buf);
    if (flush && chineseTextReady()) flushHeader();
}

// The header block, all of it. One fill and then text over it, because a
// partial repaint of a filled block has to repaint the fill anyway — and it is
// 112 rows, which is nothing next to the band it is protecting.
//
// The hierarchy, top to bottom and left to right: the bird's name, then what it
// is doing, then how hard the machine is working. Volume is the block's own
// bottom edge, since it is a quantity and not a control.
static void drawHead() {
    if (chineseTextReady()) {
        for (int i = 0; i < SCR_W * HEAD_H; i++) s_headPixels[i] = C_HEAD;
    } else {
        displayGfx().fillRect(0, 0, SCR_W, HEAD_H, C_HEAD);
    }

    // ---- the name ----------------------------------------------------------
    const bool all = chorusAllBirds();
    if (all) {
        drawHeaderText(12, NAME_Y, 3, C_ACCENT, C_HEAD, "群鳥合唱");
    } else if (chineseTextReady()) {
        const int species = chorusSpecies();
        const char* label = species >= 0 && species < SPECIES_ZH_COUNT
                                ? SPECIES_ZH[species] : chorusLabel();
        const uint8_t size = uiTextWidth(label, 3) <= 320 ? 3
                             : (uiTextWidth(label, 2) <= 320 ? 2 : 1);
        drawHeaderText(12, NAME_Y + (3 - size) * 4, size, C_TEXT, C_HEAD, label);
    } else {
        const char* label = chorusLabel();
        char shortened[57];
        size_t len = strlen(label);
        if (len > 56) {
            memcpy(shortened, label, 53);
            memcpy(shortened + 53, "...", 4);
            label = shortened;
            len = 56;
        }
        const uint8_t size = len <= 18 ? 3 : (len <= 24 ? 2 : 1);
        drawHeaderText(12, size == 3 ? NAME_Y : (size == 2 ? NAME_Y + 4 : NAME_Y + 8),
                       size, C_TEXT, C_HEAD, label);
    }

    char value[40];
    if (chineseTextReady()) {
        snprintf(value, sizeof(value), "音量  %d%%", (int)(audioGetVolume() * 100.0f + 0.5f));
    } else {
        snprintf(value, sizeof(value), "vol  %d%%", (int)(audioGetVolume() * 100.0f + 0.5f));
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%12s", value);
    drawRightColumn(NAME_Y + 10, 2, C_DIM, C_HEAD, buf);

    // ---- what it is doing --------------------------------------------------
    const char* state;
    if (!chorusEnabled()) state = chineseTextReady() ? "已暫停" : "paused";
    else if (all) state = chineseTextReady() ? "合唱" : "chorus";
    else if (chorusMode() == MODE_CHORUS) state = chineseTextReady() ? "合唱" : "chorus";
    else state = chineseTextReady() ? "獨奏" : "solo";

    snprintf(buf, sizeof(buf), "%d/%d  %s  %d", chorusSlot() + 1,
             chorusSlotCount(), state, chorusRosterSize());
    drawHeaderText(12, SUB_Y, 2, chorusEnabled() ? C_DIM : C_ACCENT, C_HEAD, buf);

    drawReadouts(true, false);
    if (chineseTextReady()) flushHeader();
}

// Volume, as the 4 px edge the header block sits on. A quantity that changes
// while a button is held wants to be readable at a glance and to cost no
// vertical space at all, and a rule that fills does both.
static void drawVolumeBar() {
    const int fill = (int)((float)SCR_W * audioGetVolume());
    displayGfx().fillRect(0, VOL_Y, fill, VOL_H, C_ACCENT);
    if (fill < SCR_W) displayGfx().fillRect(fill, VOL_Y, SCR_W - fill, VOL_H, C_RULE);
}

static void fillBottomRect(int x, int y, int w, int h, uint16_t color) {
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            s_bottomPixels[(y + row) * SCR_W + x + col] = color;
        }
    }
}

static void drawBottomStrip() {
    if (chineseTextReady() && s_bottomPixels) {
        for (int i = 0; i < SCR_W * BAR_H; i++) s_bottomPixels[i] = C_BG;
        static const char* top[3] = {"< 上一隻", "模式", "下一隻 >"};
        static const char* sub[3] = {
            "長按減音", chorusEnabled() ? "長按暫停" : "長按恢復", "長按增音"
        };
        const int zw = SCR_W / 3;
        for (int i = 0; i < 3; i++) {
            const int x = i * zw;
            const int w = (i == 2) ? SCR_W - x : zw;
            for (int border = 0; border < 2; border++) {
                fillBottomRect(x + 4, border, w - 8, 1, C_RULE);
                fillBottomRect(x + 4, BAR_H - 1 - border, w - 8, 1, C_RULE);
                fillBottomRect(x + 4 + border, 0, 1, BAR_H, C_RULE);
                fillBottomRect(x + w - 5 - border, 0, 1, BAR_H, C_RULE);
            }
            chineseTextDrawBuffer(s_bottomPixels, SCR_W, BAR_H,
                                  x + (w - uiTextWidth(top[i], 2)) / 2, 10,
                                  2, C_TEXT, C_BG, top[i]);
            chineseTextDrawBuffer(s_bottomPixels, SCR_W, BAR_H,
                                  x + (w - uiTextWidth(sub[i], 2)) / 2, 48,
                                  2, C_DIM, C_BG, sub[i]);
        }
        displayGfx().draw16bitRGBBitmap(0, BAR_Y, s_bottomPixels, SCR_W, BAR_H);
#if LYREBIRD_DEBUG_TOUCH
        Serial.println("ui: bottom strip drawn");
#endif
        return;
    }

    displayGfx().fillRect(0, BAR_Y, SCR_W, SCR_H - BAR_Y, C_BG);

    static const char* top[3] = {"< 上一隻", "模式", "下一隻 >"};
    static const char* sub[3] = {
        "長按減音", chorusEnabled() ? "長按暫停" : "長按恢復", "長按增音"
    };
    const int zw = SCR_W / 3;
    for (int i = 0; i < 3; i++) {
        int x = i * zw;
        int w = (i == 2) ? SCR_W - x : zw;
        displayGfx().fillRect(x + 4, BAR_Y, w - 8, 2, C_RULE);
        displayGfx().fillRect(x + 4, BAR_Y + BAR_H - 2, w - 8, 2, C_RULE);
        displayGfx().fillRect(x + 4, BAR_Y, 2, BAR_H, C_RULE);
        displayGfx().fillRect(x + w - 6, BAR_Y, 2, BAR_H, C_RULE);
        uiDrawText(x + (w - uiTextWidth(top[i], 2)) / 2, BAR_Y + 10, 2, C_TEXT, C_BG, top[i]);
        uiDrawText(x + (w - uiTextWidth(sub[i], 2)) / 2, BAR_Y + 48, 2, C_DIM, C_BG, sub[i]);
    }
#if LYREBIRD_DEBUG_TOUCH
    Serial.println("ui: bottom strip drawn");
#endif
}

static void drawBandFrame() {
    displayGfx().drawRect(BAND_X, BAND_Y, BAND_W, BAND_H, C_RULE);
    displayGfx().fillRect(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, C_BG);
#if !LYREBIRD_UI_GALAXY
    // Octave marks. The galaxy has no frequency axis to rule — a mark's height
    // is its pitch, but the cloud turns, so a fixed line would be a lie.
    static const float marks[] = {500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f};
    displayGfx().setTextSize(1);
    displayGfx().setTextColor(C_GRID, C_BG);
    for (float f : marks) {
        int y = yForF0(f);
        for (int x = PLOT_X; x < PLOT_X + PLOT_W; x += 6) displayGfx().drawPixel(x, y, C_GRID);
    }
#endif
}

// ---- public ----------------------------------------------------------------

void uiInit() {
#if !LYREBIRD_UI_GALAXY
    s_logSpan = logf(F_SPAN);
#endif
    displayGfx().setTextWrap(false);
    SCR_W = displayGfx().width();
    SCR_H = displayGfx().height();
    if (!s_bottomPixels) {
        s_bottomPixels = (uint16_t*)heap_caps_malloc(
            SCR_W * BAR_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_bottomPixels) Serial.println("ui: bottom buffer allocation failed");
    }
#if LYREBIRD_UI_GALAXY
    galaxyInit(PLOT_X, PLOT_Y, PLOT_W, PLOT_H);
#endif
}

void uiFullRedraw() {
    displayGfx().fillScreen(C_BG);
    drawHead();
    drawBandFrame();
    drawVolumeBar();
    drawBottomStrip();
#if LYREBIRD_UI_GALAXY
    galaxyReset();
#else
    s_sweepX = 0;
#endif
}

void uiChrome() {
    drawHead();
    drawVolumeBar();
    drawBottomStrip();
}

void uiFrame() {
    SyrinxVoiceInfo voices[SYRINX_MAX_VOICES];
    int n = syrinxSnapshot(voices, SYRINX_MAX_VOICES);

#if LYREBIRD_UI_GALAXY
    // ---- the cloud ---------------------------------------------------------
    galaxyFrame();
#else
    // ---- the sweep ---------------------------------------------------------
    bool all = chorusAllBirds();

    // clear the columns we are about to write, restoring the octave grid
    static const float marks[] = {500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f};
    for (int dx = 0; dx < SWEEP_STEP; dx++) {
        int col = s_sweepX + dx;
        displayGfx().drawFastVLine(PLOT_X + col, PLOT_Y, PLOT_H, C_BG);
        if ((col % 6) == 0) {
            for (float f : marks) displayGfx().drawPixel(PLOT_X + col, yForF0(f), C_GRID);
        }
    }

    for (int i = 0; i < n; i++) {
        if (voices[i].env <= 0.004f) continue;
        int y = yForF0(voices[i].f0);
        uint16_t c = uiVoiceColor(voices[i].tag, voices[i].env, all);
        // 3 px tall so a trace reads as a line rather than a dotted path
        int top = y - 1 < PLOT_Y ? PLOT_Y : y - 1;
        int h = (top + 3 > PLOT_Y + PLOT_H) ? PLOT_Y + PLOT_H - top : 3;
        displayGfx().fillRect(PLOT_X + s_sweepX, top, SWEEP_STEP, h, c);
    }

    s_sweepX = (s_sweepX + SWEEP_STEP) % PLOT_W;
    // leading edge, so the eye can find "now" in a full band
    displayGfx().drawFastVLine(PLOT_X + s_sweepX, PLOT_Y, PLOT_H, C_RULE);
#endif

    drawReadouts();
}
