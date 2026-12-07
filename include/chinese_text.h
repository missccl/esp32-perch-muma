#pragma once

#include <stdint.h>

void chineseTextBegin();
bool sdCardMount();
bool sdCardMounted();
void sdCardSetMounted(bool mounted);
const char* sdCardLastLog();
bool chineseTextReady();
bool chineseTextSetWeight(uint16_t weight);
int chineseTextWidth(const char* text, uint8_t size);
void chineseTextDrawBuffer(uint16_t* pixels, int bufferWidth, int bufferHeight,
                           int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text);
void chineseTextDraw(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                     const char* text);
