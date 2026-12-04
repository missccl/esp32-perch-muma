#include "radar_ui.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "chinese_text.h"
#include "display.h"
#include "ui.h"

namespace {
PsramCanvas* s_canvas = nullptr;
PsramCanvas* s_gridCanvas = nullptr;
bool s_canvasFailed = false;
bool s_gridCanvasFailed = false;
RadarPhase s_lastPhase = RadarPhase::STBY;
int s_lastPercent = -1;
bool s_textDirty = true;

const uint16_t R_BG = rgb565(4, 10, 28);
const uint16_t R_CANVAS_BG = (0 << 11) | (2 << 5) | 3;
const uint16_t R_TEXT = RGB565_WHITE;
const uint16_t C_GRID = rgb565(38, 170, 74);
const uint16_t C_TICK = rgb565(190, 230, 205);

const char* phaseName(RadarPhase phase) {
    switch (phase) {
        case RadarPhase::REC: return "REC";
        case RadarPhase::TX: return "TX";
        case RadarPhase::AI: return "AI";
        default: return "STBY";
    }
}

uint16_t phaseColor(RadarPhase phase) {
    switch (phase) {
        case RadarPhase::REC: return rgb565(70, 230, 130);
        case RadarPhase::TX: return rgb565(240, 190, 60);
        case RadarPhase::AI: return rgb565(255, 80, 70);
        default: return R_TEXT;
    }
}

uint16_t sweepColor(int value) {
    return rgb565(40 * value / 255, value, 170 * value / 255);
}

template <typename T>
void wideLine(T* canvas, int x0, int y0, int x1, int y1,
              uint16_t color, int width) {
    for (int offset = -width / 2; offset <= (width - 1) / 2; offset++) {
        if (abs(x1 - x0) >= abs(y1 - y0)) canvas->drawLine(x0, y0 + offset, x1, y1 + offset, color);
        else canvas->drawLine(x0 + offset, y0, x1 + offset, y1, color);
    }
}

template <typename T>
void wideCircle(T* canvas, int cx, int cy, int radius, uint16_t color, int width) {
    for (int offset = -width / 2; offset <= width / 2; offset++) {
        canvas->drawCircle(cx, cy, radius + offset, color);
    }
}

void decayCanvas(PsramCanvas* canvas) {
    uint16_t* pixels = canvas->getFramebuffer();
    if (!pixels) return;
    const uint16_t floorR = (R_CANVAS_BG >> 11) & 0x1F;
    const uint16_t floorG = (R_CANVAS_BG >> 5) & 0x3F;
    const uint16_t floorB = R_CANVAS_BG & 0x1F;
    for (int i = 0; i < 168 * 168; i++) {
        const uint16_t color = pixels[i];
        if (color == R_CANVAS_BG) continue;
        uint16_t red = (color >> 11) & 0x1F;
        uint16_t green = (color >> 5) & 0x3F;
        uint16_t blue = color & 0x1F;
        red = red > floorR + 2 ? red - 2 : floorR;
        green = green > floorG + 2 ? green - 2 : floorG;
        blue = blue > floorB + 2 ? blue - 2 : floorB;
        pixels[i] = (red << 11) | (green << 5) | blue;
    }
}

void drawGridAndTarget(PsramCanvas* canvas, const RadarState& state) {
    canvas->fillScreen(R_BG);
    constexpr int cx = 84;
    constexpr int cy = 84;
    for (int radius = 26; radius <= 78; radius += 26) {
        wideCircle(canvas, cx, cy, radius, C_GRID, 5);
    }
    wideLine(canvas, cx - 78, cy, cx + 78, cy, C_GRID, 5);
    wideLine(canvas, cx, cy - 78, cx, cy + 78, C_GRID, 5);
    for (int degrees = 0; degrees < 360; degrees += 30) {
        const float angle = degrees * (3.14159265f / 180.0f);
        const int x0 = cx + (int)(70 * cosf(angle));
        const int y0 = cy + (int)(70 * sinf(angle));
        const int x1 = cx + (int)(78 * cosf(angle));
        const int y1 = cy + (int)(78 * sinf(angle));
        wideLine(canvas, x0, y0, x1, y1, C_TICK, degrees % 90 == 0 ? 3 : 2);
    }
}

void cornerText(int16_t x, int16_t y, uint8_t size, uint16_t color, const char* text) {
    auto& gfx = displayGfx();
    gfx.setTextSize(size);
    gfx.setTextColor(color, R_BG);
    gfx.setCursor(x, y);
    gfx.print(text);
}

void cornerRight(int16_t right, int16_t y, uint8_t size, uint16_t color, const char* text) {
    cornerText(right - (int)strlen(text) * 6 * size, y, size, color, text);
}

void drawCardinals() {
    auto& gfx = displayGfx();
    gfx.setTextSize(2);
    gfx.setTextColor(C_TICK);
    gfx.setCursor(114, 18);
    gfx.print("N");
    gfx.setCursor(204, 112);
    gfx.print("E");
    gfx.setCursor(114, 204);
    gfx.print("S");
    gfx.setCursor(24, 112);
    gfx.print("W");
}
}

void radarUiReset() {
    if (s_canvas) s_canvas->fillScreen(R_CANVAS_BG);
    displayGfx().fillScreen(R_BG);
    s_lastPhase = RadarPhase::STBY;
    s_lastPercent = -1;
    s_textDirty = true;
}

void radarUiDraw(const RadarState& state) {
    if (!s_canvas && !s_canvasFailed) {
        s_canvas = new PsramCanvas(168, 168, 36, 36);
        if (!s_canvas || !s_canvas->begin()) {
            delete s_canvas;
            s_canvas = nullptr;
            s_canvasFailed = true;
            Serial.println("radar: canvas allocation failed");
        }
        if (s_canvas) s_canvas->fillScreen(R_CANVAS_BG);
        displayGfx().fillScreen(R_BG);
    }
    if (!s_gridCanvas && !s_gridCanvasFailed) {
        s_gridCanvas = new PsramCanvas(168, 168, 36, 36);
        if (!s_gridCanvas || !s_gridCanvas->begin()) {
            delete s_gridCanvas;
            s_gridCanvas = nullptr;
            s_gridCanvasFailed = true;
            Serial.println("radar: grid canvas allocation failed");
        }
    }

    if (s_textDirty) {
        cornerText(4, 2, 2, R_TEXT, "PERCH");
    }
    const bool phaseChanged = s_textDirty || state.phase != s_lastPhase;
    if (phaseChanged) {
        const char* phase = phaseName(state.phase);
        displayGfx().fillRect(180, 0, 60, 20, R_BG);
        cornerRight(236, 2, 2, phaseColor(state.phase), phase);
    }
    int percent = (int)(state.bestConfidence * 100.0f + 0.5f);
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (s_textDirty || percent != s_lastPercent) {
        char target[4];
        snprintf(target, sizeof(target), "%02u", state.bestConfidence > 0.0f ? 1 : 0);
        cornerText(4, 220, 2, R_TEXT, target);
        char confidence[12];
        snprintf(confidence, sizeof(confidence), "%02d%%", percent);
        displayGfx().fillRect(180, 218, 60, 22, R_BG);
        cornerRight(236, 220, 2, R_TEXT, confidence);
    }
    if (!s_canvas) {
        uiDrawText(24, 108, 1, R_TEXT, R_BG, "雷达缓冲区不足");
        return;
    }

    decayCanvas(s_canvas);
    constexpr int cx = 84;
    constexpr int cy = 84;
    const float sweep = 90.0f - state.frame * 3.6f;
    for (int i = 0; i < 120; i++) {
        const float angle = (sweep + i * 0.15f) * (3.14159265f / 180.0f);
        const float t = 1.0f - i / 120.0f;
        const int brightness = (int)(225.0f * t * t);
        wideLine(s_canvas, cx, cy, cx + (int)(76 * cosf(angle)),
                 cy - (int)(76 * sinf(angle)), sweepColor(brightness), 2);
    }
    const float leading = sweep * (3.14159265f / 180.0f);
    wideLine(s_canvas, cx, cy, cx + (int)(76 * cosf(leading)),
             cy - (int)(76 * sinf(leading)), sweepColor(255), 2);

    if (s_gridCanvas) {
        drawGridAndTarget(s_gridCanvas, state);
        const uint16_t* glow = s_canvas->getFramebuffer();
        uint16_t* grid = s_gridCanvas->getFramebuffer();
        for (int i = 0; i < 168 * 168; i++) {
            if (glow[i] == R_CANVAS_BG) continue;
            const uint16_t glowRed = (glow[i] >> 11) & 0x1F;
            const uint16_t glowGreen = (glow[i] >> 5) & 0x3F;
            const uint16_t glowBlue = glow[i] & 0x1F;
            const uint16_t gridRed = (grid[i] >> 11) & 0x1F;
            const uint16_t gridGreen = (grid[i] >> 5) & 0x3F;
            const uint16_t gridBlue = grid[i] & 0x1F;
            const uint16_t red = glowRed > gridRed ? glowRed : gridRed;
            const uint16_t green = glowGreen > gridGreen ? glowGreen : gridGreen;
            const uint16_t blue = glowBlue > gridBlue ? glowBlue : gridBlue;
            grid[i] = (red << 11) | (green << 5) | blue;
        }
        s_gridCanvas->flush();
    } else {
        drawGridAndTarget(s_canvas, state);
        s_canvas->flush();
    }
    drawCardinals();
    cornerText(4, 20, 1, sdCardMounted() ? C_TICK : rgb565(255, 80, 70),
               sdCardMounted() ? "TF" : "NO TF");
    cornerText(4, 206, 1, C_TICK, "TGT");
    cornerRight(236, 206, 1, C_TICK, "SIG");

    s_lastPhase = state.phase;
    s_lastPercent = percent;
    s_textDirty = false;
}
