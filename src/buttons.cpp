#include "buttons.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_config.h"

namespace {
constexpr uint32_t DEBOUNCE_MS = 30;
constexpr uint8_t CST816_ADDR = 0x15;

struct LogicalButton {
    bool raw = false;
    bool down = false;
    bool pressedEdge = false;
    bool released = false;
    uint32_t rawSince = 0;
    uint32_t downSince = 0;

    void prime(uint32_t now, bool pressed) {
        raw = down = pressed;
        rawSince = downSince = now;
        pressedEdge = false;
        released = false;
    }

    void update(uint32_t now, bool pressed) {
        pressedEdge = false;
        released = false;
        if (pressed != raw) {
            raw = pressed;
            rawSince = now;
        }
        if (down != raw && now - rawSince >= DEBOUNCE_MS) {
            down = raw;
            if (down) {
                downSince = now;
                pressedEdge = true;
            } else {
                released = true;
            }
        }
    }

    bool pressedFor(uint32_t now, uint32_t duration) const {
        return down && now - downSince >= duration;
    }

    bool takePressed() {
        const bool value = pressedEdge;
        pressedEdge = false;
        return value;
    }

    bool takeRelease() {
        const bool value = released;
        released = false;
        return value;
    }
};

LogicalButton s_button[2];
bool s_touchReady = false;

bool touchIsDown() {
    if (!s_touchReady) return false;
    Wire1.beginTransmission(CST816_ADDR);
    Wire1.write(0x02);
    if (Wire1.endTransmission(false) != 0) return false;
    if (Wire1.requestFrom(CST816_ADDR, (uint8_t)1) != 1) return false;
    return (Wire1.read() & 0x0F) > 0;
}
}

void buttonsBegin() {
    pinMode(board::PIN_BOOT, INPUT_PULLUP);
    s_button[BTN_BOOT].prime(millis(), digitalRead(board::PIN_BOOT) == LOW);

    pinMode(board::TP_INT, INPUT);
    pinMode(board::TP_RST, OUTPUT);
    digitalWrite(board::TP_RST, LOW);
    delay(20);
    digitalWrite(board::TP_RST, HIGH);
    delay(50);

    Wire1.begin(board::TP_SDA, board::TP_SCL);
    Wire1.beginTransmission(CST816_ADDR);
    s_touchReady = Wire1.endTransmission() == 0;
    s_button[BTN_TOUCH].prime(millis(), false);
    Serial.printf("touch: CST816 %s\n", s_touchReady ? "ready" : "not found");
    Serial.printf("buttons: boot GPIO%d, second click is the touch screen\n", board::PIN_BOOT);
}

bool buttonsAreTouch() { return s_touchReady; }

void buttonsUpdate() {
    const uint32_t now = millis();
    s_button[BTN_BOOT].update(now, digitalRead(board::PIN_BOOT) == LOW);
    s_button[BTN_TOUCH].update(now, touchIsDown());
}

bool btnPressedFor(uint8_t index, uint32_t ms) {
    return index <= BTN_TOUCH && s_button[index].pressedFor(millis(), ms);
}

bool btnWasPressed(uint8_t index) {
    return index <= BTN_TOUCH && s_button[index].takePressed();
}

bool btnWasReleased(uint8_t index) {
    return index <= BTN_TOUCH && s_button[index].takeRelease();
}
