#pragma once

#include <stdint.h>

#define AUDIO_SAMPLE_RATE 22050
#define BIRDNET_RESULT_VOLUME 0.5f

void audioInit();
void audioSetRunning(bool on);
void audioEnterSafeSilence();
bool audioRestorePlayback();
bool audioConfigureCodecForMic(uint32_t sampleRate);
void audioSetVolume(float v);
float audioGetVolume();

// Fraction of one stereo DMA block's wall time spent rendering it, smoothed.
float audioGetLoad();
