# HANDOFF — Lyrebird for SpotPear ESP32-S3-AI-1.54-MUMA

Current target is the SpotPear 1.54 inch board (ST7789 240×240, ES8311, CST816, boot on
GPIO0). The notes below the hardware section describe the earlier Waveshare 2.16 port and
are not the pinout of this board.

This edition supports one board.

## Frozen sources

- Lyrebird: `9e213a6a8a26f7b67444b732f2d28b52a0f24a46`.
- Waveshare examples and ES8311 driver: `e8e5d132978b768cce18901602b89fdb318ad41a`.
- pioarduino `55.03.311`: Arduino-ESP32 3.3.11, IDF 5.5.5.
- Arduino_GFX 1.6.9, SensorLib 0.3.3, XPowersLib 0.2.6.

The synth, chorus and generated headers are unchanged. The vendored ES8311 files carry the
Waveshare commit and Apache-2.0 notice in their headers.

## Confirmed build results

These commands have run successfully on the deliverable:

```bash
.venv/bin/pio run -e waveshare-amoled-2-16
./scripts/build-firmware.sh
python3 tools/verify_syrinx.py
python3 tools/verify_ui_readouts.py
python3 tools/verify_chinese_text.py
python3 tools/verify_font_cache.py
cd web && npm install && npm run check && npm run build
```

Results:

- Final galaxy-enabled firmware total image size: **1902288 bytes** (below the 3 MB factory
  application partition).
- PlatformIO summary RAM: **243376 bytes, 74.3%** of the board definition's 327680 bytes.
- Merged Web Serial image: **0x1e0760 bytes**, starting at offset 0.
- Firmware image: `web/static/firmware/lyrebird-waveshare-amoled-2-16.bin`.
- Manifest contains exactly one board and `new_install_prompt_erase` is false.
- Svelte check: zero errors and zero warnings. Static site emitted to `web/build/`.
- Full synth validation, UI readout checks, Chinese text buffer checks and the repeated-draw
  font-cache check all pass.
- The local flasher was opened in Kimi Code Desktop's browser: the single-board page,
  BOOT instructions, manual command and galaxy rendered correctly, and Install was
  disabled before device identification.
- Independent code review and a follow-up review closed the non-S3 fail-open install
  path, display-orientation override, header overlap, download validation, canvas
  clipping and audio fault-handling issues. Follow-up verdict: ready to merge.
- Final `git diff --check` passed and root preview temporaries were removed. Generated bird,
  calibration and galaxy data are unchanged; `src/syrinx.cpp` was subsequently changed
  intentionally to fix all four upstream accuracy failures.

The Homebrew PlatformIO on this machine uses Python 3.15.2, which pioarduino 55.03.311
rejects. `.venv` therefore contains PlatformIO 6.2.0 on Python 3.14 plus the dependencies
listed in `tool-esptoolpy/esptool.egg-info/requires.txt`. `.venv/` is ignored. The packaging
script prefers it automatically.

## Hardware implementation

### Display and touch

`display.cpp` owns the CO5300 QSPI bus and display. Pins are centralized in
`include/board_config.h`: LCD data 4/5/6/7, clock 38, CS 12, reset 39; shared I2C SDA 15 and
SCL 14. Initialization follows the Waveshare Arduino example, including MADCTL `0xA0`.

`PsramCanvas` allocates its RGB565 framebuffer from external RAM. The 454 × 232 band costs
210656 bytes. QSPI still sends through Arduino_GFX's internal DMA-sized chunks. Allocation
failure logs dimensions and free memories and disables only the band.

The old LovyanGFX-only `drawSpot` and `drawWedgeLine` calls are implemented locally. Wedge
segments use two triangles plus circular end caps rather than unbounded framebuffer writes.
Galaxy zoom, bead/spot radii and dash spacing scale by `min(w/310,h/147)`.

CST9220 uses the Waveshare coordinate transforms: max 480 × 480, swap XY, mirror X. Polling
ensures release is observed. Three 160 px zones start at y=396 and use a 30 ms debounce;
the main button timing semantics are unchanged.

### Audio

`audio_es8311.cpp` initializes standard I2S at 22050 Hz, 16-bit stereo, MCLK 42, BCLK 9,
LRCK 45, DOUT 8. MCLK is 256 times the sample rate. The ES8311 is at 0x18 with microphone
input disabled, codec volume 85 and amplifier control on GPIO46.

Each 256-frame mono synth block is clipped, scaled by software volume and duplicated into
both stereo channels. A priority-3 task on core 1 uses blocking I2S writes as DMA backpressure.
The UI's DSP percentage measures render time against one block's 11.6 ms wall time.

Pause sets `s_running=false`, waits for the current task block, panics active voices, writes
silence, mutes the codec and pulls PA low. Resume primes silence, unmutes and enables PA
before restarting rendering. No M5 Speaker or DAC code remains.

### Power

AXP2101 uses the same shared Wire bus and is not reconfigured. After 60 seconds paused, the
firmware silences audio, sleeps the AMOLED and calls `shutdown()`.

- If the rail is cut, the next cold boot may start all birds; RAM pause state is not preserved.
- If `shutdown()` returns, the firmware stays dark and paused. The first touch only wakes the
  panel. There is deliberately no deep-sleep/reboot path.

## Host preview and synth accuracy fixes

`tools/preview_galaxy.py` now uses 454 × 232 and the same screen-space two-axis camera fit as
the firmware. The 4 s, 9 s and 20 s PNGs were generated and visually inspected: threads,
beads/halos and dashed crosses are present with no blank frame or abnormal clipping.
`docs/band-preview.png` is the 20 s render.

`tools/verify_syrinx.py` originally reproduced four upstream failures: envelope 0.313, AM
0.000255, contour peak 466.02 cents and 1.012% of samples above 5 cents. Targeted fixes now
make the complete checker pass:

- Attack uses the closed form's time comparison, fixing a duration-capped attack boundary
  that previously dropped the envelope from about 1.0 to 0.687 at one sample. Exponential
  decay is re-anchored every 32 samples to stop long-note drift. Maximum error: 1.62e-06.
- AM uses exact cos/sin at each control boundary and advances the recursive oscillator for
  the following sample. Maximum pressure-factor error: 4.90e-07.
- Contour-kink blocks evaluate exact log-pitch per sample while retaining the block's
  vibrato ramp; ordinary blocks retain the multiplicative ramp. A final partial control
  block divides by its actual sample count instead of 32. Peak error: 6.79 cents and only
  18 samples above 5 cents.

Generated bird, calibration and galaxy data were not edited. The Python verification model
was updated to mirror these algorithms, including control-block ordering.

## Web flasher

The page and firmware manifest contain only the Waveshare board. The browser filter retains
Espressif native USB and `boardForChip` rejects anything that is not ESP32-S3. Existing
esptool-js reset, retry and error handling are retained.

The download-mode instruction is: hold BOOT while reconnecting USB or powering on, release
BOOT, then choose the USB JTAG/serial debug unit. Old M5Stack video, poster, caption track,
binaries, manifests and sitemap were removed. SEO uses no fabricated deployment origin.

## 中文本地化

设备通过项目内 FreeType 直接生成 RGB565 抗锯齿位图，不再调用 OpenFontRender
绘制接口。常用 103 个中英文、数字和标点字形缓存到 PSRAM，避免 DSP 更新时反复读取
字体文件。按钮、音量、合唱/独奏、暂停/恢复、关机提示和全部 2423 个鸟名均为中文。
`include/bird_names_zh.h` 与 `SPECIES` 顺序一致，由 `tools/generate_bird_names.py` 生成；
名称来自 IOC 多语言名录、AviList 编译数据及 12 条旧学名人工核对修正。
`tools/verify_bird_names.py` 检查数量、空项、中文字符和异名修正；标题按实际像素宽度
选择字号，不再按 UTF-8 字节数截断长中文名。
已移除 12 × 12 小点阵及生成脚本。提供 `assets/fonts/NotoSansSC.ttf`，复制到 TF 根目录的
`NotoSansSC.ttf`，并保留 `OFL.txt` 许可证。TF 使用 SPI2：SCK 2、MISO 3、MOSI 1、CS 41；
AMOLED 使用 SPI3，避免 GFX 长期占用 SPI2 时使 SD 写命令失效。正常字体读取和 USB 接收器
共用 SdFat，字体流读取时钟为 20 MHz；`LYREBIRD_FONT_UPLOAD=1` 时可用
`tools/push_font.py` 通过 USB 写入字体，不需要读卡器，也不会格式化卡片。
扬声器默认音量已按用户要求设为 0%，需要时长按 C 提高。

烧录网页的语言、操作说明、状态和常见错误提示均为简体中文，页面声明 `zh-CN`。
芯片、USB、MAC、命令及 esptool 原始技术日志保留原文。README 与分享图片已同步中文化。
网页实测文字完整、布局正常。USB 已写入并校验完整字体（17772300 字节，CRC32
`9178B332`）及许可证；正式固件启动日志确认 `font: loaded /NotoSansSC.ttf`，随后星图和
ES8311 正常初始化。中文清晰度、右上音量与 DSP、底部按钮和连续星图均已由用户目视确认。

## Hardware validation

Validated on the connected Waveshare board (`303A:1001`, MAC `44:bd:8d:60:cb:6c`):

- CO5300, CST9220, ES8311 and the 454 × 232 PSRAM canvas all initialize successfully.
- Raw touch press and release work. A/C short presses select birds, holds change volume,
  B toggles pause/resume, and a single-species short B switches chorus/solo.
- B pause produces `B hold: chorus paused`; after 60 seconds the firmware logs
  `pause timeout: going dark`, then the USB serial device disappears. PWR starts a cold boot.
- CLI upload passes Hash verification. Chrome Web Serial identifies the ESP32-S3 and matching
  board, writes the merged image, reports `Installed.`, and the firmware starts normally.
- The user confirmed audible birdsong and a normal star visualization and three-button UI.
- The built-in Kimi browser did not present its USB picker, even after a manual click. The same
  local page worked in system Chrome; this environment limitation is not a firmware failure.

Not yet established by those tests:

- stereo PCM quality, silence while paused, and clicks on resume;
- battery-powered AXP2101 behaviour and the fallback path when `shutdown()` returns;
- multi-touch and visual inspection of display orientation and colours;
- a return from `shutdown()` without an actual power cut.

## Deliberate non-goals

Fire/CoreS3 compatibility, IMU, RTC, microphone, Wi-Fi features, OTA, species search,
new audio features and deployment of the flasher. TF storage is used only for the Chinese font
and its license. No automatic commit, push or deployment is
part of the port.
