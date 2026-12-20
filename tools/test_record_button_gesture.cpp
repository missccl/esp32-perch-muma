#include <cassert>
#include <cstdint>

#include "record_button_gesture.h"

int main() {
    using Gesture = RecordButtonGesture;
    Gesture button;
    assert(button.press(100) == Gesture::NONE);
    assert(button.poll(599) == Gesture::NONE);
    assert(button.poll(600) == Gesture::RECORD);
    assert(button.poll(601) == Gesture::NONE);

    assert(button.press(1000) == Gesture::NONE);
    assert(button.press(1200) == Gesture::NONE);
    assert(button.press(1400) == Gesture::WIFI_SETUP);
    assert(button.poll(2000) == Gesture::NONE);

    assert(button.press(3000) == Gesture::NONE);
    assert(button.press(3200) == Gesture::NONE);
    assert(button.poll(3700) == Gesture::RECORD);
    assert(button.press(4000) == Gesture::NONE);
    button.reset();
    assert(button.poll(5000) == Gesture::NONE);

    assert(button.press(UINT32_MAX - 100) == Gesture::NONE);
    assert(button.press(100) == Gesture::NONE);
    assert(button.press(300) == Gesture::WIFI_SETUP);

    assert(button.press(1000) == Gesture::NONE);
    assert(button.press(1500) == Gesture::RECORD);
    assert(button.press(1600) == Gesture::NONE);
    assert(button.press(1700) == Gesture::WIFI_SETUP);
}
