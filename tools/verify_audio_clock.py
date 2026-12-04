#!/usr/bin/env python3
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
failures = []


def require(condition, message):
    if not condition:
        failures.append(message)


def text(path):
    file = ROOT / path
    if not file.exists():
        failures.append(f"missing {path}")
        return ""
    return file.read_text(encoding="utf-8")


def function_body(source, signature):
    start = source.find(signature)
    if start < 0:
        return ""
    brace = source.find("{", start + len(signature))
    if brace < 0:
        return ""
    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[brace + 1:index]
    return ""


board = text("include/board_config.h")
require(re.search(r"I2S_DIN\s*=\s*10\s*;", board) is not None, "ES8311 DIN must be GPIO10")
require(re.search(r"I2S_DOUT\s*=\s*8\s*;", board) is not None, "ES8311 DOUT must be GPIO8")
require(re.search(r"I2S_MCLK\s*=\s*16\s*;", board) is not None, "ES8311 MCLK must be GPIO16")
require(re.search(r"I2S_BCLK\s*=\s*9\s*;", board) is not None, "ES8311 BCLK must be GPIO9")
require(re.search(r"I2S_LRCK\s*=\s*45\s*;", board) is not None, "ES8311 LRCK must be GPIO45")
require(re.search(r"LCD_BL\s*=\s*42\s*;", board) is not None, "backlight must be GPIO42")
require(re.search(r"PIN_BOOT\s*=\s*0\s*;", board) is not None, "boot key must be GPIO0")

audio_h = text("include/audio.h")
for declaration in ("audioEnterSafeSilence", "audioRestorePlayback"):
    require(declaration in audio_h, f"audio.h lacks {declaration}")
require(re.search(r"BIRDNET_RESULT_VOLUME\s+0\.5f", audio_h) is not None,
        "result volume must remain 0.5")

audio = text("src/audio_es8311.cpp")
require(re.search(r"CODEC_VOLUME\s+85", audio) is not None, "codec volume must remain 85")
safe = function_body(audio, "void audioEnterSafeSilence()")
restore = function_body(audio, "bool audioRestorePlayback()")
if audio:
    require(bool(safe), "audioEnterSafeSilence is missing")
    require(bool(restore), "audioRestorePlayback is missing")
if safe:
    for token in ("s_running = false", "waitAudioIdle", "syrinxPanic", "writeSilence",
                  "es8311_voice_mute", "digitalWrite(board::PA_CTRL, LOW)", "s_i2s.end"):
        require(token in safe, f"safe silence lacks {token}")
    require(safe.find("s_running = false") < safe.find("s_i2s.end"),
            "render must stop before releasing the playback bus")
if restore:
    require("startPlaybackBus" in restore, "restore must use the 22.05 kHz playback bus helper")
    require("writeSilence" in restore, "restore must prime silence")
    require("es8311_voice_mute(s_codec, true)" in restore, "restore must leave codec muted")
    require("digitalWrite(board::PA_CTRL, LOW)" in restore, "restore must leave PA off")
    require("audioSetRunning(true)" not in restore, "restore must not auto-start audible playback")

mic_h = text("include/mic_input.h")
require("micRecordWindow" in mic_h, "mic_input.h lacks micRecordWindow")
require("micWindowBuffer" in mic_h, "mic_input.h lacks reusable window buffer")
require("void (*onProgress)()" in mic_h, "recording must accept a radar progress callback")
require("288000" in mic_h, "microphone window must be 288000 bytes")

mic = text("src/mic_input.cpp")
record = function_body(mic, "size_t micRecordWindow(")
if mic:
    require("#define GAIN_33DB 10" in mic,
            "ES7210 baseline gain must remain the verified 33 dB value 10")
    require("regWrite(0x02, 0x81)" in mic,
            "ES7210 clock setup must restore the verified baseline after the A/B experiment")
    require("regWrite(0x06, 0x04)" in mic,
            "ES7210 power-down register must restore the verified baseline after the A/B experiment")
    for token in ("MIC_SAMPLE_RATE", "I2S_SLOT_MODE_MONO", "GAIN_33DB", "MALLOC_CAP_SPIRAM",
                  "heap_caps_malloc", "WARMUP_MS", "s_raw[i]", "audioEnterSafeSilence",
                  "audioRestorePlayback"):
        require(token in mic, f"mic input lacks {token}")
    require(mic.count("heap_caps_malloc") == 1, "window allocation must have one call site")
    require("s_window == nullptr" in mic, "window must be allocated only once")
if record:
    require(record.find("audioEnterSafeSilence") < record.find("s_rx.begin"),
            "safe silence must precede 48 kHz RX")
    require(record.count("goto finish") >= 3, "all recording failures must share the restore path")
    require("finish:" in record, "recording needs one cleanup path")
    require(record.rfind("audioRestorePlayback") > record.find("finish:"),
            "cleanup must restore 22.05 kHz playback or safe silence")
    require("onProgress();" in record, "recording must service the radar while RX is blocked")

platform = text("platformio.ini")
require(re.search(r"LYREBIRD_MIC_TEST=0", platform) is not None,
        "microphone hardware test path must be disabled by default")

main = text("src/main.cpp")
require("appBirdnetSetup" in main and "appBirdnetLoop" in main,
        "main must delegate microphone capture and playback to the BirdNET app")
app = text("src/app_birdnet.cpp")
require("app: manual record begin" in app and "app: manual record end" in app,
        "BirdNET app must delegate bounded manual capture to the DJI host")
require("linkSendPcm" not in app,
        "manual DJI mode must not upload the obsolete fixed-size board PCM window")
require("chorusSetSlot(result.speciesIndex + 1)" in app,
        "playback must select the matched species past the all-birds slot")
require("chorusSetMode(MODE_CHORUS)" in app,
        "playback must reuse V1.0 single-species chorus timing")
require("audioSetVolume(BIRDNET_RESULT_VOLUME)" in app, "playback must restore 50% volume")

if failures:
    for failure in failures:
        print(f"FAIL: {failure}")
    sys.exit(1)
print("audio clock checks passed: ES7210, one-time PCM buffer, safe restore, disabled test path")
