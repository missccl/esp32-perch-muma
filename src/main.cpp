// Lyrebird + BirdNET on SpotPear ESP32-S3-AI-1.54-MUMA.
#include <Arduino.h>

#include "app_birdnet.h"
#include "audio.h"
#include "board_power.h"
#include "buttons.h"
#include "chorus.h"
#include "display.h"
#include "font_receiver.h"
#include "chinese_text.h"
#if LYREBIRD_FONT_UPLOAD
#include "font_receiver.h"
#endif
#include "ui.h"

// mbedTLS TLS 1.3 handshakes + HTTPS client need more than the default 8 KB loopTask stack.
size_t getArduinoLoopTaskStackSize(void) { return 24576; }

void setup() {
    Serial.setRxBufferSize(4096);
    Serial.begin(115200);
    Serial.println("Lyrebird + BirdNET starting on SpotPear ESP32-S3 1.54 MUMA");

    if (!boardDisplayBegin()) Serial.println("display: ST7789 init failed");
    if (!boardPowerBegin()) Serial.println("power: side key is a hardware latch; shutdown disabled");

    buttonsBegin();
    chineseTextBegin();
#if LYREBIRD_FONT_UPLOAD
    fontReceiverRun();
#endif
    uiInit();
    audioInit();
    chorusInit();
    appBirdnetSetup();
}

void loop() {
    fontReceiverPoll();
    appBirdnetLoop();
}
