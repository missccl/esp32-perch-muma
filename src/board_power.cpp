#include "board_power.h"

#include <Arduino.h>

// The side power key drives the load-switch latch. There is no AXP2101,
// so software cannot cut the rail.
bool boardPowerBegin() { return false; }

void boardPowerShutdown() {}
