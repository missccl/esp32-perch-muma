#pragma once

#include <stdint.h>

// Two clicks. BTN_BOOT is the side BOOT key (GPIO0). BTN_TOUCH is a tap
// anywhere on the CST816. The other side key cuts power in hardware.
enum : uint8_t { BTN_BOOT = 0, BTN_TOUCH = 1 };

void buttonsBegin();
void buttonsUpdate();
bool btnPressedFor(uint8_t index, uint32_t ms);
bool btnWasPressed(uint8_t index);
bool btnWasReleased(uint8_t index);
bool buttonsAreTouch();

// Kept so the 480 px layout check still compiles. This board does not use it.
#define TOUCH_HIT_Y 398
