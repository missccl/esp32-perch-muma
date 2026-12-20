# PERCH｜ESP32 小鸟雷达与鸟叫合成器

PERCH 是一个基于 ESP32-S3 的系列项目。当前目标板是 SpotPear ESP32-S3-AI-1.54-MUMA（240×240）：

- **v1.0｜鸟叫合成器**：用鸟类鸣管物理模型实时合成 2423 种鸟叫，提供中文界面、群鸟合唱、单鸟应答和独奏。
- **v1.1｜小鸟雷达**：用麦克风听取鸟叫，在 Mac 上运行 BirdNET 识别种类，再让 ESP32 显示中文资料和贴纸，并播放 Lyrebird 实时合成的鸟叫。

> 演示中的合成声音不是预置录音。v1.0 的触摸合成器与 v1.1 的听声识鸟均可在同一款开发板上复现。

[视频讲解](#视频讲解) · [版本与素材](#系列版本与素材) · [v1.1 复现](#v11-复现) · [v1.0 复现](#v10-复现) · [构建与验证](#构建与验证) · [许可证与致谢](#许可证与致谢)

## 视频讲解

每一期对应的视频讲解统一发布在以下账号，可在这里查看 v1.0、v1.1 及后续版本：

| 平台 | 每一期视频讲解地址 |
| --- | --- |
| [![X 视频讲解](https://img.shields.io/badge/X-%E8%A7%86%E9%A2%91%E8%AE%B2%E8%A7%A3-000000?logo=x&logoColor=white)](https://x.com/emwstudio) | **X**：<https://x.com/emwstudio> |
| [![B 站视频讲解](https://img.shields.io/badge/B%E7%AB%99-%E8%A7%86%E9%A2%91%E8%AE%B2%E8%A7%A3-00A1D6?logo=bilibili&logoColor=white)](https://space.bilibili.com/492428186) | **B 站**：<https://space.bilibili.com/492428186> |
| [![YouTube 视频讲解](https://img.shields.io/badge/YouTube-%E8%A7%86%E9%A2%91%E8%AE%B2%E8%A7%A3-FF0000?logo=youtube&logoColor=white)](https://www.youtube.com/@emw_studio) | **YouTube**：<https://www.youtube.com/@emw_studio> |

## 系列版本与素材

| 版本 | 主要功能 | 视频与图片素材 |
| --- | --- | --- |
| **v1.0（固件标签 v1.0.0）** | 2423 种鸟叫、中文界面、群鸟合唱、单鸟应答、独奏、触摸操作 | [GIF 预览](docs/demo.gif) · [4K Demo 视频](docs/demo.mp4) |
| **v1.1（固件标签 `v1.1.0`）** | BirdNET 听声识鸟、雷达扫描、中文资料与贴纸、Lyrebird 合成音、DJI 收音、局域网桥接 | [实机效果图](docs/assets/perch-v1.1-radar.jpg) · [GIF 预览](docs/demo-v1.1.gif) · [4K Demo 视频](docs/demo-v1.1.mp4) |

### v1.1 实机效果图

![PERCH v1.1 小鸟雷达待机扫描界面](docs/assets/perch-v1.1-radar.jpg)

### v1.1 Demo

[![esp32-perch v1.1 小鸟雷达实机演示 GIF](docs/demo-v1.1.gif)](docs/demo-v1.1.mp4)

**[点击动画观看完整 v1.1 Demo（4K，约 28 秒，含声音）](docs/demo-v1.1.mp4)**。GIF 仅用于静音预览。

### v1.0 Demo

[![esp32-perch v1.0 实机演示 GIF](docs/demo.gif)](docs/demo.mp4)

**[点击动画观看完整 v1.0 Demo（4K，约 14 秒，含声音）](docs/demo.mp4)**。GIF 仅用于静音预览。

## v1.1：小鸟雷达

当前源码固件默认使用云端 BirdNET 服务器 `https://huggingfaced-chan-perch-zh.hf.space`，无需自行填写地址。需要更换服务器时，可在在线安装器的 Wi-Fi 与云端设置中保存自定义 URL，或还原默认服务器；已保存的自定义地址会保留。

首次未配置 Wi-Fi 时屏幕会显示配网二维码；在待机或结果画面快速连按 BOOT 三次（每次间隔小于 0.5 秒）也可重新打开。扫描二维码连接热点后访问 `http://192.168.4.1` 配网，短按 BOOT 或触摸屏幕可退出。单次 BOOT 操作会等待 0.5 秒以区分三连按；录音和云端请求期间暂不能使用此快捷方式。

### 工作流程

1. 短按侧面 **BOOT**（GPIO0）或触摸屏幕开始录音，再按一次停止；建议录制约 6 秒，最短 3 秒，最长 30 秒自动停止。结果页上 BOOT 返回雷达，触摸在合唱和独奏之间切换。另一侧按键是硬件电源锁。
2. Mac 使用 BirdNET Analyzer 2.4 分析录音，按 1.5 秒步长切 3 秒窗口并取最高分；当前模型为 **6522 个类别**。
3. 宿主匹配 Lyrebird 合成音索引、花叔鸟类贴纸和中文资料，并按物种配对缓存到 TF 卡。
4. ESP32 从 `REC → TX → AI → RESULT` 显示进度，结果页展示中文名、拉丁学名、命名者与年份、贴纸及 BirdNET 置信度。
5. **只要进入结果页且该鸟有合成音，就直接播放**，不再以 60% 置信度额外阻止播放；无合成音时显示“暂无合成音”，不播放其他鸟替代。

60% 阈值目前用于是否准备新的物种资料。低于 60% 但 TF 已有完整缓存时，也可进入结果页；低于 60% 且没有完整缓存时返回雷达页。低分不会自动反复重录。

### 界面与节奏

- 雷达页使用荧光绿扫描线、方位字母、目标数、置信度和 `STBY / REC / TX / AI` 状态。
- 结果页左侧为加粗的中文名、拉丁学名、命名者与年份，右侧为 160×160 无外框贴纸。
- 下方为单鸟合成动画，最底部仅显示 BirdNET 置信度及必要的降级状态。
- 有合成音时以固定 `0.5` 数字增益，沿用 v1.0 的单物种泊松鸣叫节奏。
- 录音、上传和推理期间静音；雷达页以 10 fps 扫描。
- 不足 3 秒取消本次录音并返回 `STBY`；识别中短按可中止并重新开始；结果页短按返回雷达。

### v1.1 复现

#### 1. 准备硬件

- SpotPear ESP32-S3-AI-1.54-MUMA（240×240，N16R8）与 TF 卡，具体引脚见硬件章节。
- 一台运行 macOS 的 MacBook，当前版本在 macOS 上验证。
- DJI Mic Mini 接收器与麦克风；本期手动起停识别使用 `PERCH_AUDIO_INPUT=dji`。
- 开发板和 Mac 连接同一路由器。首次烧录需要一次 USB，之后可由电池供电并通过局域网工作。

#### 2. 获取 v1.1 源码

```bash
git clone https://github.com/emwstudio/esp32-perch.git
cd esp32-perch
git switch --detach v1.1.0
```

v1.1 需要根据自己的 Wi-Fi 和输入设备从源码构建，**不要直接烧录仓库中供 v1.0 使用的旧合并镜像**，也不要提交包含个人路由器凭据的固件。

#### 3. 准备 Mac 主机环境

```bash
python3.14 -m venv .venv
.venv/bin/python -m pip install \
  'birdnet==1.6.0' 'ai-edge-litert==2.4.1' \
  'onnxruntime==1.32.0' 'Pillow==11.3.0' \
  'platformio==6.2.0' 'pyserial>=3.3'
brew install ffmpeg
```

模型及标签的固定 SHA256 见 [听声识鸟协议与资源桥说明](docs/birdnet-protocol.md)。首次准备模型、贴纸和资料需要网络；模型准备好后 BirdNET 在 Mac 离线运行，命中 TF 配对缓存后无需重复下载贴纸资料。

#### 4. 写入中文字体

先将 TF 卡插入开发板，把 `platformio.ini` 中的 `LYREBIRD_FONT_UPLOAD` 设为 `1` 并烧录，然后运行：

```bash
.venv/bin/python tools/push_font.py --port /dev/cu.usbmodem3101
```

工具会将 `assets/fonts/NotoSansSC.ttf` 和 `OFL.txt` 写入 TF 卡根目录，并校验 CRC32。看到两条 `verified` 后，将 `LYREBIRD_FONT_UPLOAD` 改回 `0`。此步骤只需执行一次，v1.0 与 v1.1 共用字体。

#### 5. 配置 Wi-Fi 并烧录 v1.1

```bash
export PERCH_WIFI_SSID='你的路由器名称'
export PERCH_WIFI_PASSWORD='你的路由器密码'
./scripts/build-firmware.sh
.venv/bin/pio run -e spotpear-muma-1-54 -t upload \
  --upload-port /dev/cu.usbmodem3101
```

真实密码只通过当前终端环境变量注入，不写入仓库。若两个变量为空，固件会尝试使用开发板已经保存的路由器配置。

进入下载模式：**按住 BOOT，重新插拔 USB 或重新上电，然后松开 BOOT**，选择 `USB JTAG/serial debug unit` 端口。正常使用设备时不要按住 BOOT。

#### 6. 启动 DJI 与局域网桥接

先确认 DJI 接收器的音频设备编号：

```bash
ffmpeg -f avfoundation -list_devices true -i ""
```

然后启动桥接：

```bash
PERCH_TRANSPORT=wifi PERCH_WIFI_HOST=perch.local PERCH_WIFI_PORT=8765 \
PERCH_AUDIO_INPUT=dji PERCH_AVFOUNDATION_DEVICE=:0 \
BIRDNET_APP_DATA="$PWD/.superpowers/birdnet-cache/models" \
  .venv/bin/python tools/birdnet_bridge.py --listen --port /dev/cu.usbmodem3101
```

- `PERCH_AVFOUNDATION_DEVICE` 按上一步看到的 `Wireless Mic Rx` 编号调整。
- `PERCH_WIFI_HOST=perch.local` 使用 mDNS 自动发现；若电脑无法解析该名称，改为路由器分配给开发板的实际 IP，例如 `PERCH_WIFI_HOST=192.168.2.28`。
- `--port` 在 Wi-Fi 模式下仅用于兼容原启动命令，不会访问 USB。
- 路由器或连接暂时中断时宿主会自动重试；不传 `PERCH_TRANSPORT=wifi` 时仍保留原串口模式。

烧录完成后，ESP32 可拔掉 USB 并改电池供电，DJI 接收器继续连接 Mac。

## v1.0：鸟叫合成器

### 功能亮点

- **2423 种鸟类**：包含 12724 个音节和 2442 首鸣唱，全部鸟名已中文化。
- **群鸟合唱与单鸟模式**：开局自动轮换多种鸟类，也可以逐个选择品种。
- **合唱 / 独奏**：单鸟位置支持四只鸟相互应答，或一只鸟连续鸣唱。
- **中文界面**：标题、鸟名、音量、模式、暂停及关机提示均为简体中文。
- **动态可视化**：星图轨迹随鸣叫包络变化，镜头跟随当前发声的鸟。
- **本地合成**：声音不依赖网络，设备中不存放鸟叫音频样本。
- **中文烧录页**：通过 Web Serial 安装固件，自动识别目标开发板。
- **自动关机**：暂停约 60 秒后关闭音频、屏幕和电源。

### 工作原理

Lyrebird 不是录音播放器，而是物理建模合成器：

1. 上游项目分析真实鸟叫，提取音高、时长、起音、声音强弱变化、颤音等参数。
2. 原始录音只用于分析，不作为音频样本打包进设备。
3. ESP32 使用 **Mindlin–Laje 鸟类鸣管振荡器**和音高跟踪声道模型，实时计算每一个音符。
4. 调度器按照不同鸟类的鸣叫序列组织合唱、应答和独奏，并加入细微的音高、节奏和响度差异。

本项目移植自 [sha5b/M5Stack-Lyrebird](https://github.com/sha5b/M5Stack-Lyrebird)，上游基线为 `9e213a6a8a26f7b67444b732f2d28b52a0f24a46`。本仓库针对 ESP32-S3 目标板重新适配显示、触摸、音频和电源驱动，不包含 M5Stack Fire、CoreS3 或 M5Unified。

### v1.0 复现

#### 1. 获取发布版本

```bash
git clone https://github.com/emwstudio/esp32-perch.git
cd esp32-perch
git checkout v1.0.0
```

稳定版：[v1.0.0 Release](https://github.com/emwstudio/esp32-perch/releases/tag/v1.0.0)。

#### 2. 烧录固件

使用中文 Web Serial 页面：

```bash
cd web
npm install
npm run dev
```

在 Chrome、Edge 或 Opera 中打开终端给出的本地地址，按页面提示安装。

发布到 GitHub Pages：把仓库 Settings → Pages 的 Source 选成 **GitHub Actions**。推到 `main` 后，工作流构建 `web/` 并发布到 `https://<用户名>.github.io/<仓库名>/`。项目站的 `/<仓库名>` 前缀会写进页面，固件和脚本不会请求到域名根目录。用 Chrome、Edge 或 Opera 打开该地址即可烧录。

也可以用 esptool 直接烧录合并镜像：

```bash
esptool.py --chip esp32s3 write_flash 0x0 \
  web/static/firmware/lyrebird-spotpear-muma-1-54.bin
```

首次使用还需按 [写入中文字体](#4-写入中文字体) 完成一次字体安装。

#### 3. 触摸操作

这块板只有两颗可点击的键，原来的三块触摸区收成它们：

| 按键 | 短按 |
| --- | --- |
| BOOT（GPIO0） | 雷达页开始或停止录音；结果页返回雷达 |
| 触摸屏 | 录音流程与 BOOT 相同；结果页切换合唱 / 独奏 |
| 侧面电源键 | 硬件开关，固件读不到 |

共有 **2424 个循环位置**：第 1 位为群鸟合唱，第 2–2424 位各对应一种鸟。群鸟合唱位置短按“模式”无效。

当前固件开机停在雷达页，识别成功后以 50% 音量播放该鸟。电源键切断供电后，下次冷启动回到雷达页。

## 硬件

| 部件 | 型号 / 参数 |
| --- | --- |
| 主控 | ESP32-S3R8，240 MHz，8 MB 八线 PSRAM，16 MB 闪存 |
| 屏幕 | 1.54 英寸 ST7789，240 × 240，SPI。DC 47、CS 5、SCLK 4、MOSI 2、RST 38、背光 42（低电平亮） |
| 触摸 | CST816，SDA 11、SCL 7、INT 12、RST 6。整屏是第二颗按键 |
| 按键 | BOOT 为 GPIO0。另一侧电源键是硬件锁存，不是 GPIO |
| 音频 | ES8311。MCLK 16、BCLK 9、LRCK 45、DOUT 8、DIN 10、功放 46。I²C SDA 15、SCL 14 |
| 存储 | TF 卡 SPI：SCK 17、MOSI 18、MISO 21、CS 13。保存中文字体、许可证及贴纸/资料缓存 |
| v1.1 外部输入 | DJI Mic Mini，USB 数字音频连接 Mac |

屏幕使用 SPI3，TF 使用 SPI2。TF 卡不用于存放鸟叫音频样本或 BirdNET 模型。

## 从源码构建

工具链固定为 pioarduino `55.03.311`（Arduino-ESP32 3.3.11 / IDF 5.5.5），需要 Python 3.10–3.14；Node.js 20 或更新版本用于烧录网页。

```bash
python3.14 -m venv .venv
.venv/bin/python -m pip install 'platformio==6.2.0'
.venv/bin/python -m pip install \
  'bitstring!=4.2.0,>=3.1.6' 'cryptography>=43.0.0' 'pyserial>=3.3' \
  'reedsolo<1.8,>=1.5.3' 'PyYAML>=5.1' intelhex 'rich_click<2' 'click<9'
.venv/bin/pio run -e spotpear-muma-1-54
.venv/bin/pio run -e spotpear-muma-1-54 -t upload
```

构建合并镜像和网页烧录清单：

```bash
./scripts/build-firmware.sh
```

## 构建与验证

```bash
for test in tools/verify_*.py; do
  .venv/bin/python "$test" || exit 1
done
./scripts/build-firmware.sh

cd web
npm run check
npm run build
```

当前验证覆盖：

- 全部 12724 个音节的合成器校验、2423 个中文鸟名和物种映射。
- 中文字体缓存、标题排版、雷达与结果页、按钮边框和触摸热区。
- BirdNET 候选选择、手动起停、DJI 录音、长录音滑窗、缓存与结果帧。
- TCP 连接、读写、失败重试、断开重连和路由器凭据注入。
- 目标板的显示、触摸、实际鸟鸣、中文字体、CLI 刷写及 Web Serial 安装。
- v1.1 已实测 Mac 与 ESP32 通过普通路由器局域网完成 `REC → TX → AI → RESULT` 和合成音播放。

实机识别记录和限制见 [验证记录](docs/birdnet-validation.md)。

## 目录结构

```text
assets/                 字体、许可证、合成器校准数据
docs/                   Demo、效果图、协议与验证记录
include/                鸟类、中文鸟名、显示、网络及板级配置
src/                    合成器、调度、雷达、结果页和硬件驱动
tools/                  数据生成、资源桥、字体写入、预览与验证工具
web/                    中文 Web Serial 烧录页
partitions.csv          应用分区
platformio.ini          目标板构建配置
```

主要模块：

- `src/syrinx.cpp`、`src/chorus.cpp`：鸣管合成器与鸣叫调度。
- `src/app_birdnet.cpp`：v1.1 手动起停和 `REC → TX → AI → RESULT` 状态机。
- `src/radar_ui.cpp`、`src/result_ui.cpp`：雷达与识别结果界面。
- `src/birdnet_link.cpp`、`tools/wifi_serial.py`：PBRD 帧与 TCP/串口传输。
- `tools/birdnet_bridge.py`：BirdNET、DJI 录音、候选匹配、缓存与结果分发。
- `tools/wifi_build_config.py`：在构建时注入 Wi-Fi 凭据，避免写入源码。
- `src/ui.cpp`、`src/chinese_text.cpp`：中文界面、字体宽度与抗锯齿渲染。
- `src/display.cpp`、`src/galaxy.cpp`：AMOLED 驱动与动态星图。
- `src/audio_es8311.cpp`：22.05 kHz 立体声 PCM 音频任务。
- `src/font_receiver.cpp`、`tools/push_font.py`：通过 USB 安全写入字体。

修改鸟类数据后，重新生成并检查：

```bash
python3 tools/generate_bird_names.py
python3 tools/verify_bird_names.py
python3 tools/generate_species_map.py
python3 tools/verify_species_map.py
```

## 许可证与致谢

原项目：**[Lyrebird](https://github.com/sha5b/Lyrebird)**，作者 **Shahab Nedaei · variable.gallery**。

本项目的移植和修改遵循原项目的 **CC BY-NC-SA 4.0（非商业使用）**许可证。鸟类数据、原始录音来源及第三方依赖分别遵循各自许可证：

- 原始录音来自 xeno-canto 和 iNaturalist，本仓库不分发这些音频。
- 鸟贴纸来自 [huashu-bird-sticker（花叔）](https://github.com/alchaincyf/huashu-bird-sticker)，按 **CC BY 4.0** 使用并保留署名；数据及第三方材料按各自条款处理。
- 中文资料使用 AviList（CC BY 4.0）、AVONET（CC BY 4.0）、IOC World Bird List（CC BY 3.0）及项目说明中列明的其他来源。
- 中文字体使用 Noto Sans SC，并附 OFL 许可证。
- 中文鸟名主要来自 IOC World Bird List 多语言名录（CC BY 3.0），辅以 AviList 编译数据（CC BY 4.0）及 12 条旧学名人工核对修正。
- BirdNET 模型、BirdNET Analyzer 及其标签遵循各自上游条款。
- ES8311 驱动保留 Apache-2.0 声明。
- Arduino_GFX、SensorLib 和 XPowersLib 保留各自上游许可证。

更详细的移植记录、验证数据和待办事项见 [HANDOFF.md](HANDOFF.md)。
