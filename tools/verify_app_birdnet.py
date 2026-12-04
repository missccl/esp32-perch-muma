#!/usr/bin/env python3
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
failures = []


def require(condition, message):
    if not condition:
        failures.append(message)


def read(path):
    file = ROOT / path
    if not file.exists():
        failures.append(f"missing {path}")
        return ""
    return file.read_text(encoding="utf-8")


def body(source, signature):
    start = source.find(signature)
    if start < 0:
        return ""
    opening = source.find("{", start + len(signature))
    if opening < 0:
        return ""
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1:index]
    return ""


header = read("include/app_birdnet.h")
source = read("src/app_birdnet.cpp")
for state in ("RADAR_IDLE", "RECORDING", "UPLOADING", "INFERRING", "RESULT", "SAFE_SILENCE"):
    require(state in header, f"missing app state {state}")
for interface in ("appBirdnetSetup", "appBirdnetLoop", "appBirdnetButton"):
    require(interface in header, f"missing {interface}")
    require(interface in source, f"implementation lacks {interface}")
require("app: manual record begin" in source and "app: manual record end" in source,
        "boot and touch must explicitly start and stop manual DJI capture")
require("app: manual record cancel" in source and "3000" in source,
        "recordings shorter than 3 seconds must cancel before TX")
require("30000" in source, "manual recording must stop automatically after 30 seconds")
require("250" in source, "manual stop must pass through a visible TX preparation phase")
require("linkSendPcm" not in source, "manual DJI mode must not upload the old board PCM window")
require("linkPoll" in source, "app must poll recognition results")
require("linkService();" in body(source, "void appBirdnetLoop"),
        "main loop must service WiFi and mDNS even while idle")
require("serviceRadar();" in body(source, "void appBirdnetLoop"),
        "main loop must share the same throttled radar service")
require("120000" in source, "inference and resource transfer need an independent timeout")
for token in ("s_window", "s_recordStarted", "startAttempt", "finishManualRecording", "linkAbort",
              "宿主断开或识别超时", "资料获取失败", "TF 读写失败", "暂无该鸟合成音"):
    require(token in source, f"manual/resilience path lacks {token}")
require("RadarState state{radarPhase(s_state), s_window" in source,
        "radar must expose the current window counter")
require("case RECORDING: return RadarPhase::REC;" in source,
        "microphone recording must keep the REC status")
require("case UPLOADING: return RadarPhase::TX;" in source,
        "PCM upload must use the distinct TX status")
require("RadarPhase::LISTEN" not in source,
        "redundant LISTEN status must not reappear during upload")
button = body(source, "void appBirdnetButton")
require("setState(RADAR_IDLE)" in button, "result button must return to radar without recording")
require("radarUiReset" in button, "result-to-radar transition must clear old result text and credits")
require("startAttempt" in button, "button must start a bounded attempt or abort/restart")
require("finishManualRecording" in button, "second press must stop the current recording")

setup = body(source, "void appBirdnetSetup")
require("chorusSetEnabled(false)" in setup, "startup must not auto-play chorus")
require("audioSetRunning(false)" in setup or "audioEnterSafeSilence" in setup,
        "startup must remain silent")
require("linkInit" in setup, "setup must initialize the bounded USB link")
require("INPUT_PULLUP" in setup, "boot key must use the onboard pull-up")
require("PIN_BOOT" in setup, "boot key is GPIO0 on the SpotPear board")
require("BTN_BOOT" in source and "BTN_TOUCH" in source and "buttonsUpdate" in source,
        "record clicks come from the boot key and the touch screen")

drawing = body(source, "void drawResult")
require("result.confidence < 0.60f" not in drawing and "置信度不足 未播放" not in drawing,
        "a displayed result must not be marked as rejected merely because confidence is below 60 percent")
result = body(source, "void acceptResult")
require("retry next window" not in result and "recordWindow" not in result,
        "low confidence must not restart recording automatically")
require("cacheLookup(result.scientificName, result.mapVersion" in result,
        "result path must verify the complete cache before playback or drawing")
require("status != CACHE_HIT" in result and "setState(RADAR_IDLE)" in result
        and "radarUiReset()" in result,
        "missing or incomplete cache must return to radar instead of showing placeholders")
require(result.find("cacheLookup(result.scientificName") < result.find("chorusSetSlot"),
        "cache validation must happen before playback starts")
require(result.find("status != CACHE_HIT") < result.find("drawResult(result)"),
        "cache failure must return before the result page is drawn")
require("result.confidence >= 0.60f" not in result,
        "every displayed result with synthesis must play, including confidence below 60 percent")
for token in ("speciesIndex >= 0", "SPECIES_COUNT",
              "chorusSetSlot", "chorusSetMode(MODE_CHORUS)", "galaxySetSpecies",
              "audioSetVolume(BIRDNET_RESULT_VOLUME)", "audioSetRunning(true)"):
    require(token in result, f"result path lacks {token}")
require("audioEnterSafeSilence" in result, "rejected results must remain silent")
require("linkLog" in result, "device must report whether solo playback started or was rejected")
require("s_resultHasSynthesis = playable" in result,
        "each result must record whether its bounded synthesis canvas is active")
require("chorusSetSlot(result.speciesIndex + 1)" in result,
        "zero-based BirdNET species must map past the all-birds slot to the correct solo species")

main = read("src/main.cpp")
require("appBirdnetSetup" in main and "appBirdnetLoop" in main,
        "main must delegate to the BirdNET state machine")
loop = body(main, "void loop()")
require("appBirdnetLoop" in loop, "main loop must poll BirdNET")
app_loop = body(source, "void appBirdnetLoop")
require("chorusTick" in app_loop, "result mode must keep scheduling Lyrebird notes")
require("new " not in app_loop, "main loop must not allocate memory per frame")
require("s_state == RESULT && s_resultHasSynthesis" in app_loop,
        "no-synthesis results must not flush the stale full-size galaxy over text and panels")
for legacy in ("btnPressedFor", "PAUSE_OFF_MS", "VOL_HOLD_MS", "sleepNow", "chorusSetSlot(chorusSlot()"):
    require(legacy not in loop, f"legacy gesture/timeout remains active: {legacy}")

result_ui = read("src/result_ui.cpp")
require("confidence >= 0.60f" not in result_ui and "entry.speciesIndex >= 0" in result_ui,
        "result UI must show synthesis whenever the displayed species has it, without a confidence gate")
galaxy_h = read("include/galaxy.h")
galaxy = read("src/galaxy.cpp")
require("galaxySetSpecies" in galaxy_h and "galaxySetSpecies" in galaxy,
        "galaxy needs single-species selection")
require("s_onlySpecies" in galaxy, "galaxy must filter other species in result mode")

host = read("tools/birdnet_bridge.py")
require("--listen" in host, "host bridge needs serial listen mode")
require("FrameReader" in host and "pack_frame" in host, "host must use PBRD codec")
require("CACHE_QUERY" in host, "host must query TF before file transfer")
require("FILE_META" in host and "FILE_STICKER" in host, "host must commit sticker before meta")
require("send_file" in host and "wait_ack" in host, "host file transfer must be stop-wait")
require("WifiSerial" in host and "PERCH_TRANSPORT" in host,
        "host must support WiFi transport in addition to the serial port")
require("PERCH_WIFI_HOST\", \"perch.local\"" in host,
        "host must discover the ESP32 on the existing LAN via mDNS")
require("recognize_long_pcm" in host and "handle_device_log" in host,
        "host must support manual continuous recording and best-window recognition")
require("manual record begin" in host and "manual record end" in host,
        "host must react to the manual capture commands")
require("recognize_pcm" in host, "host must run offline BirdNET, not an online API")
require("PERCH_AUDIO_INPUT" in host and "avfoundation" in host,
        "host must support optional DJI avfoundation input")
require("capture_external_pcm() or pcm" in host,
        "DJI mode must replace inference PCM without changing the serial protocol")
require("if recognition.confidence >= 0.60:" in host,
        "host must prepare resources at the unified 60 percent threshold")
require("save_recording_diagnostics(pcm, recognition)" in host,
        "host must save every real recording and its candidates")
require("save_recording_diagnostics(pcm, None)" in host,
        "host must retain the original WAV when recognition fails")
require("cache_status = 4" in host, "host must distinguish TF error=4 from resource download failures")
require("DeviceAborted" in host and "except DeviceAborted" in host,
        "host must recover from a device abort instead of exiting")
require("waiting for device" in host, "idle serial listening must not exit after 30 seconds")

if failures:
    for failure in failures:
        print(f"FAIL: {failure}")
    sys.exit(1)
print("BirdNET app checks passed: bounded state flow, silent recording, validated solo and host serial bridge")
