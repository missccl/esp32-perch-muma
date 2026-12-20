#pragma once

#include <stdint.h>

class RecordButtonGesture {
public:
    enum Action { NONE, RECORD, WIFI_SETUP };
    static constexpr uint32_t INTERVAL_MS = 500;

    Action press(uint32_t now) {
        if (count_ && now - lastPress_ >= INTERVAL_MS) {
            count_ = 1;
            lastPress_ = now;
            return RECORD;
        }
        lastPress_ = now;
        if (++count_ == 3) {
            reset();
            return WIFI_SETUP;
        }
        return NONE;
    }

    Action poll(uint32_t now) {
        if (count_ && now - lastPress_ >= INTERVAL_MS) {
            reset();
            return RECORD;
        }
        return NONE;
    }

    void reset() { count_ = 0; }

private:
    uint32_t lastPress_ = 0;
    uint8_t count_ = 0;
};
