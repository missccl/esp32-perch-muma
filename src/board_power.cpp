#include "board_power.h"

#include <Arduino.h>
#include <driver/rtc_io.h>

#include "board_config.h"

// SpotPear sp-esp32-s3-1.54-muma drives RTC GPIO 3 high to keep the board
// latched on battery power and pulls it low with RTC hold on shutdown.
bool boardPowerBegin() {
    const auto pin = static_cast<gpio_num_t>(board::POWER_HOLD);
    rtc_gpio_hold_dis(pin);
    rtc_gpio_init(pin);
    rtc_gpio_set_direction(pin, RTC_GPIO_MODE_OUTPUT_ONLY);
    rtc_gpio_set_level(pin, 1);
    return true;
}

void boardPowerShutdown() {
    const auto pin = static_cast<gpio_num_t>(board::POWER_HOLD);
    rtc_gpio_set_level(pin, 0);
    rtc_gpio_hold_en(pin);
}
