// Lyrebird + BirdNET on SpotPear ESP32-S3-AI-1.54-MUMA.
#include <Arduino.h>

#include "app_birdnet.h"
#include "audio.h"
#include "board_config.h"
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

void setup() {
    pinMode(board::LCD_BL, OUTPUT);
    digitalWrite(board::LCD_BL, board::LCD_BL_ACTIVE_LOW ? LOW : HIGH);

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
