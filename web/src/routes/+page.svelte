<script lang="ts">
	import { onMount, onDestroy } from 'svelte';
	import { asset, base } from '$app/paths';
	import { createGalaxy, type GalaxyHandle } from '$lib/galaxy';
	import {
		Installer,
		isSupported,
		boardForChip,
		isEspressifAppPort,
		ESPRESSIF_VID,
		type BoardMeta,
		type DeviceInfo,
		type FirmwareMeta
	} from '$lib/installer';
	import {
		CANONICAL_URL,
		SITE_TITLE,
		SITE_DESCRIPTION,
		SITE_KEYWORDS,
		SITE_NAME,
		SITE_LOCALE,
		OG_IMAGE,
		OG_IMAGE_WIDTH,
		OG_IMAGE_HEIGHT,
		OG_IMAGE_ALT,
		ARTIST,
		PARENT_PROJECT,
		REPO_URL,
		jsonLd
	} from '$lib/seo';
	import { writeCardAssets } from '$lib/assets';
	import { SerialMonitor } from '$lib/monitor';

	const LD_JSON = `<script type="application/ld+json">${jsonLd()}</scr` + 'ipt>';
	const ogImage = OG_IMAGE.startsWith('http') ? OG_IMAGE : asset(OG_IMAGE);

	type Stage = 'idle' | 'connecting' | 'ready' | 'erasing' | 'flashing' | 'done' | 'error';

	let backdrop: HTMLCanvasElement;
	let galaxy: GalaxyHandle | null = null;

	let supported = true;
	let stage: Stage = 'idle';
	let error = '';
	let errorHint = '';
	let progress = 0;
	let log: string[] = [];

	let installer = new Installer();
	let device: DeviceInfo | null = null;
	let meta: FirmwareMeta | null = null;
	let board: BoardMeta | null = null;

	// Set once the board answers: what it actually is, against what is selected.
	let detected: BoardMeta | null = null;
	// True when the picked port is an ESP32-S3 running its application rather
	// than its ROM bootloader: flashable only after entering download mode.
	let appPort = false;
	// VID/PID of the port we last tried, so a failure can be explained in terms of
	// the board it actually was.
	let portIds: { vid: number; pid: number } | null = null;
	let cardNote = '';
	let cardBusy = false;
	let cardAbort: AbortController | null = null;
	let flashErased = false;

	// Serial monitor & TF diagnostics/format state
	const monitor = new SerialMonitor();
	let monitorOpen = false;
	let monitorBusy = false;
	let monitorNote = '';
	let monitorError = '';
	let monitorLines: string[] = [];
	let monitorEl: HTMLPreElement | null = null;
	let monitorCopied = false;
	let formatConfirm = false;

	// Wi-Fi & Cloud BirdNET Server NVS provisioning over USB Serial
	let wifiSsid = '';
	let wifiPass = '';
	let cloudServerUrl = '';
	let wifiNote = '';
	let wifiError = '';

	$: mismatch = detected !== null && board !== null && detected.id !== board.id;
	$: canInstall =
		stage === 'ready' && detected !== null && board !== null && detected.id === board.id;

	onMount(async () => {
		supported = isSupported();
		galaxy = createGalaxy(backdrop);

		try {
			// A cached manifest or image here means flashing stale firmware, so
			// bypass the HTTP cache.
			const res = await fetch(`${base}/firmware/firmware.json`, { cache: 'no-store' });
			if (!res.ok) throw new Error(`固件清单 HTTP 错误：${res.status}`);
			const data = (await res.json()) as FirmwareMeta;
			const candidate = data.boards?.[0];
			if (
				data.boards?.length !== 1 ||
				!candidate ||
				candidate.chipFamily !== 'ESP32-S3' ||
				candidate.chip !== 'esp32s3'
			) {
				throw new Error('固件清单不是唯一的 SpotPear ESP32-S3 镜像。');
			}
			meta = data;
			board = candidate;
		} catch {
			error = '固件清单加载失败，请刷新页面后重试。';
		}
	});

	onDestroy(() => {
		galaxy?.destroy();
		void monitor.close();
	});

	function fail(e: unknown, fallback: string) {
		const message = e instanceof Error ? e.message : String(e);
		// The user closing the port picker is not an error worth shouting about.
		if (/No port selected|cancelled|The user aborted|NotFoundError/i.test(message)) {
			stage = device ? 'ready' : 'idle';
			return;
		}
		error = /[\u4e00-\u9fff]/.test(message) ? message : fallback;
		errorHint = hintFor(message);
		stage = 'error';
	}

	/**
	 * "Failed to open serial port" almost always means the OS refused access
	 * rather than anything being wrong with the board, and the fix is
	 * platform-specific — so say which one.
	 */
	function hintFor(message: string): string {
		const noBootloader =
			/Failed to connect|Timed out waiting for packet|invalid head of packet|no sync|Cannot read|Wrong boot mode/i.test(
				message
			);

		// An Espressif device is an ESP32-S3 on its own USB, so none of the advice
		// below applies to it: there is no bridge, no DTR/RTS circuit and no cable
		// that will fix it. It just was not in download mode.
		if (noBootloader && portIds?.vid === ESPRESSIF_VID) {
			return '开发板未进入下载模式。请按住 BOOT 并重新插拔 USB 或重新上电，松开 BOOT 后再次连接，选择“USB JTAG/serial debug unit”。';
		}

		// Board never entered the ROM loader — auto-reset did not take. The screen
		// blanking and coming back several times during this is the reset sequence
		// working as intended, so say so: it reads like a fault and is not one.
		if (noBootloader) {
			return '开发板复位后运行了现有固件，而没有进入烧录引导程序。请使用数据线并关闭其他串口工具，按住 BOOT 重新插拔 USB 或上电，松开后重试。下方 esptool 日志可区分启动模式错误与同步无响应。';
		}

		const denied = /Failed to open|Access denied|NetworkError|already open|in use/i.test(message);
		if (!denied) return '';

		const ua = navigator.userAgent;
		if (/Linux|X11/.test(ua) && !/Android/.test(ua)) {
			return 'Linux 的串口设备通常属于 dialout 用户组。请运行 sudo usermod -aG dialout $USER，然后注销并重新登录，再重启浏览器。同时请关闭占用串口的其他工具。';
		}
		if (/Mac OS X/.test(ua)) {
			return '请关闭占用串口的串口监视器或 IDE，然后重试。';
		}
		return '请关闭占用串口的其他程序，然后重试。';
	}

	function addLog(line: string) {
		// esptool-js emits progress with \r; keep the tail bounded.
		const clean = line.replace(/\r/g, '').trimEnd();
		if (clean) log = [...log, clean].slice(-600);
	}

	async function connect(showAll = false) {
		if (monitorOpen) await disconnectMonitor();
		error = '';
		errorHint = '';
		log = [];

		// Reuse an already-granted port so "Try again" does not re-prompt;
		// "Start over" drops the installer when a different board is wanted.
		if (!installer.hasPort() || showAll) {
			try {
				await installer.requestPort(showAll);
			} catch (e) {
				return fail(e, '未选择设备。');
			}
		}

		portIds = installer.portIds();
		appPort = isEspressifAppPort(portIds);
		if (appPort) {
			// Do not even try: the reset would drop this USB device and the browser
			// would lose the handle, which looks exactly like a board rebooting
			// forever. Say what to do instead.
			error = '此端口对应正在运行的开发板固件，不是烧录引导程序。';
			errorHint = '';
			stage = 'error';
			return;
		}

		stage = 'connecting';
		try {
			device = await installer.connect(addLog);
			detected = meta ? boardForChip(device.chip, meta.boards) : null;
			if (!detected) {
				error = `不支持的芯片：${device.chip}。此固件仅支持 ESP32-S3。`;
				stage = 'error';
				await installer.disconnect();
				return;
			}
			board = detected;
			addLog(`--- 已识别 ${detected.name}（${detected.chipFamily}）`);
			stage = 'ready';
		} catch (e) {
			await installer.disconnect();
			device = null;
			// The handle may point at a USB device that no longer exists; make the
			// next attempt pick one again rather than retry against a ghost.
			installer.forgetPort();
			fail(e, '设备未响应，请重新插拔 USB 后重试。');
		}
	}

	async function eraseDevice() {
		if (stage !== 'ready' || !board || !detected || detected.id !== board.id) return;
		error = '';
		errorHint = '';
		stage = 'erasing';
		try {
			await installer.erase(addLog);
			flashErased = true;
			stage = 'ready';
		} catch (e) {
			fail(e, '闪存擦除失败。');
			await installer.disconnect();
		}
	}

	async function install() {
		if (stage !== 'ready' || !board || !detected || detected.id !== board.id) return;
		error = '';
		errorHint = '';
		stage = 'flashing';
		progress = 0;

		try {
			const version = meta?.version ?? 'dev';
			const res = await fetch(
				`${base}/firmware/${board.image}?v=${encodeURIComponent(version)}`,
				{ cache: 'no-store' }
			);
			if (!res.ok) throw new Error(`固件镜像 HTTP 错误：${res.status}`);
			const image = new Uint8Array(await res.arrayBuffer());
			// Pages gzips the .bin. The browser has already decoded the body, so
			// Content-Length is the compressed size and is smaller than the image.
			if (image.byteLength < 0x10000 || image[0] !== 0xe9) {
				throw new Error('下载内容不是合并的 ESP32 固件镜像。');
			}

			await installer.flash(board, image, (f) => (progress = f));

			stage = 'done';
		} catch (e) {
			fail(e, '固件写入失败。');
		} finally {
			await installer.disconnect();
		}
	}

	function startOver() {
		installer = new Installer();
		device = null;
		detected = null;
		appPort = false;
		error = '';
		errorHint = '';
		log = [];
		progress = 0;
		flashErased = false;
		stage = 'idle';
	}

	async function loadCard() {
		if (monitorOpen) await disconnectMonitor();
		cardAbort?.abort();
		cardAbort = new AbortController();
		cardBusy = true;
		cardNote = '请选择正在运行的开发板（不要按住 BOOT）';
		try {
			await writeCardAssets((message) => (cardNote = message), cardAbort.signal);
		} catch (cause) {
			cardNote = cause instanceof Error ? cause.message : '写入失败';
		} finally {
			cardBusy = false;
		}
	}

	function appendMonitorLine(line: string) {
		monitorLines = [...monitorLines, line].slice(-1200);
		if (line.includes('SD_DIAG_END ok=1')) {
			monitorNote = 'TF 卡检测成功。';
		} else if (line.includes('SD_DIAG_END ok=0')) {
			monitorNote = 'TF 卡仍未挂载。可以下载日志发给我分析，或尝试下方的“格式化 TF 卡”。';
		} else if (line.includes('SD_FORMAT_DONE ok=1')) {
			monitorNote = 'TF 卡格式化并重新挂载成功！';
		} else if (line.includes('SD_FORMAT_ERROR')) {
			monitorNote = 'TF 卡格式化失败，请查看下方日志或下载日志分析。';
		} else if (line.includes('MIC_TEST_DONE ok=1')) {
			monitorNote = 'ES8311 板载麦克风录音测试成功，可在下方查看峰值 (peak) 与电平 (rms)。';
		} else if (line.includes('MIC_TEST_ERROR')) {
			monitorNote = '板载麦克风测试失败，请查看下方日志。';
		} else if (line.includes('WIFI_SET_OK')) {
			wifiNote = 'Wi-Fi 已保存到开发板 NVS，正在连接路由器…';
		} else if (line.includes('WIFI_SET_ERROR')) {
			wifiError = 'Wi-Fi 保存失败，请检查名称或密码长度。';
		} else if (line.includes('WIFI_CLEAR_OK')) {
			wifiNote = '已清除 NVS 中的 Wi-Fi 配置，开发板屏幕已显示配网二维码。';
		} else if (line.includes('WIFI_PORTAL_STARTED')) {
			wifiNote = '开发板屏幕已显示配网二维码，请用手机扫码或连接屏幕提示的热点。';
		} else if (line.includes('link: ip=')) {
			const ip = line.split('link: ip=')[1]?.trim();
			if (ip) wifiNote = `开发板已连上 Wi-Fi，IP：${ip}（局域网地址 perch.local:8765）`;
		} else if (line.includes('SERVER_SET_OK cleared')) {
			wifiNote = '已清除云端服务器地址，开发板将使用局域网识别主机模式。';
		} else if (line.includes('SERVER_SET_OK url=')) {
			const url = line.split('SERVER_SET_OK url=')[1]?.trim();
			wifiNote = `云端识别服务器已保存到 NVS：${url}`;
		} else if (line.includes('SERVER_SET_ERROR')) {
			wifiError = '服务器 URL 无效（必须以 https:// 或 http:// 开头）。';
		} else if (line.includes('CLOUD_TEST_OK')) {
			wifiNote = '云端 BirdNET 服务器连接成功（HTTP 200）！可以拔掉 USB 去花园使用了。';
		} else if (line.includes('CLOUD_TEST_ERROR')) {
			wifiError = `云端测试失败：${line.split('CLOUD_TEST_ERROR')[1]?.trim() ?? '请查看下方日志'}`;
		}
		queueMicrotask(() => {
			if (monitorEl) monitorEl.scrollTop = monitorEl.scrollHeight;
		});
	}

	function encodeHex(value: string): string {
		if (!value) return '-';
		return Array.from(new TextEncoder().encode(value))
			.map((b) => b.toString(16).padStart(2, '0'))
			.join('');
	}

	function handleMonitorState(connected: boolean, note?: string) {
		monitorOpen = connected;
		if (note) monitorNote = note;
		if (!connected) formatConfirm = false;
	}

	async function connectMonitor(showAll = false): Promise<boolean> {
		monitorError = '';
		monitorBusy = true;
		try {
			await monitor.open(showAll, appendMonitorLine, handleMonitorState);
			return true;
		} catch (e) {
			const message = e instanceof Error ? e.message : String(e);
			if (!/No port selected|cancelled|The user aborted|NotFoundError/i.test(message)) {
				monitorError = /[\u4e00-\u9fff]/.test(message)
					? message
					: `无法打开串口：${message}`;
			}
			return false;
		} finally {
			monitorBusy = false;
		}
	}

	async function disconnectMonitor() {
		monitorError = '';
		formatConfirm = false;
		await monitor.close(handleMonitorState, appendMonitorLine);
	}

	async function ensureMonitorOpen(): Promise<boolean> {
		if (monitor.isOpen()) return true;
		return connectMonitor(false);
	}

	async function saveWifiToBoard() {
		wifiError = '';
		wifiNote = '';
		const ssid = wifiSsid.trim();
		if (!ssid) {
			wifiError = '请先输入 2.4 GHz Wi-Fi 名称（SSID）。';
			return;
		}
		const ssidBytes = new TextEncoder().encode(ssid);
		const passBytes = new TextEncoder().encode(wifiPass);
		if (ssidBytes.length > 32) {
			wifiError = 'Wi-Fi 名称超过 32 字节限制。';
			return;
		}
		if (passBytes.length > 64) {
			wifiError = 'Wi-Fi 密码超过 64 字节限制。';
			return;
		}
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在将 Wi-Fi 写入开发板 NVS…';
		try {
			const cmd = `PERCH_WIFI_SET ${encodeHex(ssid)} ${encodeHex(wifiPass)}`;
			await monitor.send(cmd, appendMonitorLine, `PERCH_WIFI_SET ssid=${ssid} (密码已隐藏)`);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '发送 Wi-Fi 配置失败。';
		}
	}

	async function queryWifiStatus() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在查询开发板 Wi-Fi 状态（结果见下方串口日志）…';
		try {
			await monitor.send('PERCH_WIFI_GET', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '查询 Wi-Fi 状态失败。';
		}
	}

	async function showWifiQrPortal() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在切换到屏幕配网二维码模式…';
		try {
			await monitor.send('PERCH_WIFI_PORTAL', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '启动配网二维码失败。';
		}
	}

	async function clearBoardWifi() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在清除开发板已保存的 Wi-Fi…';
		try {
			await monitor.send('PERCH_WIFI_CLEAR', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '清除 Wi-Fi 配置失败。';
		}
	}

	async function saveCloudServer() {
		wifiError = '';
		wifiNote = '';
		const url = cloudServerUrl.trim().replace(/\/+$/, '');
		if (!url) {
			wifiError = '请输入云端服务器 URL（例如 https://你的用户名-perch-birdnet.hf.space）。';
			return;
		}
		if (!/^https?:\/\//i.test(url)) {
			wifiError = '服务器地址必须以 https:// 或 http:// 开头。';
			return;
		}
		if (new TextEncoder().encode(url).length > 160) {
			wifiError = '服务器地址超过 160 字节限制。';
			return;
		}
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在将云端服务器地址写入开发板 NVS…';
		try {
			await monitor.send(
				`PERCH_SERVER_SET ${encodeHex(url)}`,
				appendMonitorLine,
				`PERCH_SERVER_SET url=${url}`
			);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '保存云端服务器地址失败。';
		}
	}

	async function clearCloudServer() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在清除云端服务器地址…';
		try {
			await monitor.send('PERCH_SERVER_SET -', appendMonitorLine);
			cloudServerUrl = '';
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '清除云端服务器失败。';
		}
	}

	async function testCloudServer() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在通过开发板 Wi-Fi 测试云端服务器 /health（若 Space 正在唤醒可能需要 15–30 秒）…';
		try {
			await monitor.send('PERCH_CLOUD_TEST', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '发送云端测试命令失败。';
		}
	}

	async function runCardDiagnose() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在获取设备信息并诊断 TF 卡…';
		try {
			await monitor.send('PERCH_INFO', appendMonitorLine);
			await monitor.send('PERCH_SD_DIAG', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '发送诊断命令失败。';
		}
	}

	async function runCardFormat() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在格式化 TF 卡（FAT32/exFAT），请不要拔掉 USB 或 TF 卡…';
		try {
			await monitor.send('PERCH_SD_FORMAT', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '发送格式化命令失败。';
		}
	}

	async function runMicTest() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在通过板载 ES8311 麦克风录音 1 秒（48 kHz）…';
		try {
			await monitor.send('PERCH_MIC_TEST', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '发送麦克风测试命令失败。';
		}
	}

	async function rebootFromMonitor() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '已发送重启命令，开发板重启后可能需要重新点击“打开串口”。';
		try {
			await monitor.send('PERCH_REBOOT', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '发送重启命令失败。';
		}
	}

	function downloadMonitorLog() {
		if (!monitorLines.length) return;
		const now = new Date();
		const stamp = [
			now.getFullYear(),
			String(now.getMonth() + 1).padStart(2, '0'),
			String(now.getDate()).padStart(2, '0'),
			'-',
			String(now.getHours()).padStart(2, '0'),
			String(now.getMinutes()).padStart(2, '0'),
			String(now.getSeconds()).padStart(2, '0')
		].join('');
		const header = [
			`# Perch Serial Log`,
			`# Firmware manifest: ${meta?.version ?? 'unknown'}`,
			`# Exported: ${now.toISOString()}`,
			''
		].join('\n');
		const blob = new Blob([header + monitorLines.join('\n') + '\n'], {
			type: 'text/plain;charset=utf-8'
		});
		const url = URL.createObjectURL(blob);
		const a = document.createElement('a');
		a.href = url;
		a.download = `perch-serial-log-${stamp}.txt`;
		document.body.appendChild(a);
		a.click();
		a.remove();
		URL.revokeObjectURL(url);
	}

	async function copyMonitorLog() {
		if (!monitorLines.length) return;
		try {
			await navigator.clipboard.writeText(monitorLines.join('\n'));
			monitorCopied = true;
			setTimeout(() => (monitorCopied = false), 1500);
		} catch {
			// clipboard blocked; text is selectable
		}
	}

	function clearMonitorLog() {
		monitorLines = [];
		monitorNote = '';
		monitorError = '';
	}

	// --- Fallback path, for browsers and machines without working Web Serial ---

	$: manualCommand = board
		? `esptool.py --chip ${board.chip} write_flash 0x0 ${board.image}`
		: '';

	let copied = false;
	async function copyCommand() {
		try {
			await navigator.clipboard.writeText(manualCommand);
			copied = true;
			setTimeout(() => (copied = false), 1500);
		} catch {
			// clipboard blocked; the text is selectable anyway
		}
	}
</script>

<svelte:head>
	<title>{SITE_TITLE}</title>
	<meta name="description" content={SITE_DESCRIPTION} />
	<meta name="keywords" content={SITE_KEYWORDS} />
	{#if CANONICAL_URL}<link rel="canonical" href={CANONICAL_URL} />{/if}
	<meta property="og:type" content="website" />
	<meta property="og:site_name" content={SITE_NAME} />
	<meta property="og:title" content={SITE_TITLE} />
	<meta property="og:description" content={SITE_DESCRIPTION} />
	{#if CANONICAL_URL}<meta property="og:url" content={CANONICAL_URL} />{/if}
	<meta property="og:locale" content={SITE_LOCALE} />
	<meta property="og:image" content={ogImage} />
	<meta property="og:image:width" content={String(OG_IMAGE_WIDTH)} />
	<meta property="og:image:height" content={String(OG_IMAGE_HEIGHT)} />
	<meta property="og:image:alt" content={OG_IMAGE_ALT} />
	<meta name="twitter:card" content="summary_large_image" />
	<meta name="twitter:title" content={SITE_TITLE} />
	<meta name="twitter:description" content={SITE_DESCRIPTION} />
	<meta name="twitter:image" content={ogImage} />
	<meta name="twitter:image:alt" content={OG_IMAGE_ALT} />
	{@html LD_JSON}
</svelte:head>

<canvas class="backdrop" bind:this={backdrop} aria-hidden="true"></canvas>

<main>
	<header>
		<div class="titleline">
			<h1>Lyrebird</h1>
			<span class="badge">SpotPear ESP32-S3-AI-1.54-MUMA</span>
		</div>
		<p class="strap">
			<span>ESP32-S3R8 · 8 MB PSRAM · 16 MB 闪存</span><b>/</b>
			<span>2423 种鸟类 · 12724 个音节</span><b>/</b>
			<span>22.05 kHz 设备端实时合成</span><b>/</b>
			<span>中文和贴纸放在 TF 卡</span>
		</p>

		<p class="lede">
			口袋里的黎明合唱。设备使用 Mindlin–Laje 鸟类鸣管物理模型，实时合成
			2423 种鸟类的鸣唱，与<a href={PARENT_PROJECT.url}>{PARENT_PROJECT.name}</a>使用相同的振荡器。
			不保存录音：每个音符都由气囊压力与鸣管张力这两个真实鸟类也会控制的参数计算而来。
		</p>
		<p class="lede">
			开机后屏幕亮起并显示白色 PERCH，然后进入雷达。侧面 BOOT 开始或停止录音，触摸屏幕切换合唱和独奏。
			这块板用侧面 BOOT 和触摸屏两颗按键操作。连接 SpotPear 1.54 寸板，即可从此页面烧录。
		</p>

		<p class="note">开发板是 240 × 240 ST7789 屏。侧面 BOOT 和触摸屏是两颗按键；另一侧是硬件电源键。</p>
	</header>

	{#if !supported}
		<div class="notice warn">
			<strong>此浏览器无法访问 USB 设备。</strong>
			<p>
				需要支持 Web Serial 的浏览器。请使用新版 Chrome、Edge 或 Opera；
				Safari 和移动端浏览器不支持。也可以使用下方手动烧录方式写入同一固件。
			</p>
		</div>
	{:else}
		<section class="step" class:muted={stage !== 'idle' && stage !== 'connecting'}>
			<h2><span class="num">01</span> 连接设备</h2>

			{#if device}
				<dl class="deflist">
					<div><dt>芯片</dt><dd class="mono">{device.chip}</dd></div>
					<div><dt>MAC 地址</dt><dd class="mono">{device.mac}</dd></div>
					<div><dt>USB</dt><dd class="mono">{device.port}</dd></div>
					<div><dt>开发板</dt><dd>{detected?.name ?? '未识别'}</dd></div>
				</dl>
			{:else}
				<p>请使用 USB 数据线连接开发板。设备通过 ESP32-S3 原生 USB 烧录，选择框会筛选乐鑫设备。</p>
				<div class="actions">
					<button class="primary" on:click={() => connect()} disabled={stage === 'connecting'}>
						{stage === 'connecting' ? '正在连接…' : '连接设备'}
					</button>
					<button on:click={() => connect(true)} disabled={stage === 'connecting'}>
						显示全部端口
					</button>
				</div>
				<p class="note">
					<b>下载模式：</b>按住 <b>BOOT</b> 并重新插拔 USB 或重新上电，然后松开 BOOT。
					点击“连接设备”，选择 <span class="mono">USB JTAG/serial debug unit</span>。
				</p>
				<p class="note">如果之后重新烧录时无法自动进入引导程序，请重复上述 BOOT 操作。正常使用时不要按住 BOOT。</p>
			{/if}
		</section>

		<section class="step">
			<h2><span class="num">02</span> 选择开发板</h2>
			<p>这里只提供适用于 SpotPear ESP32-S3-AI-1.54-MUMA 的 ESP32-S3 固件。连接时会先读取芯片，芯片与固件匹配后才能安装。</p>
			<div class="actions">
				{#each meta?.boards ?? [] as b (b.id)}
					<button class:on={board?.id === b.id} on:click={() => (board = b)}>
						{b.name}
					</button>
				{/each}
			</div>
			{#if mismatch && detected}
				<div class="notice warn">
					<strong>检测到不同的开发板。</strong>
					<p>芯片为 {detected.chipFamily}，与所选固件不匹配。只有芯片和固件匹配后才能安装。</p>
				</div>
			{/if}
		</section>

		<section class="step" class:muted={!device}>
			<h2><span class="num">03</span> 安装固件</h2>

			{#if stage === 'flashing'}
				<div class="bar"><span style="width: {Math.round(progress * 100)}%"></span></div>
				<p class="note mono">正在写入固件 — {Math.round(progress * 100)} %</p>
			{:else if stage === 'done'}
				<div class="notice ok">
					<strong>安装完成。</strong>
					<p>屏幕应亮起并显示白色 PERCH。如果仍然全黑，拔掉 USB，按电源键再开机。按住 BOOT 会停在下载模式。</p>
				</div>
				<div class="actions"><button on:click={startOver}>烧录另一块开发板</button></div>
			{:else if stage === 'erasing'}
				<p class="note">正在擦除整片闪存。请不要拔掉 USB。擦除后屏幕会全黑，需要马上再安装。</p>
			{:else}
				<div class="actions">
					<button class="primary" on:click={install} disabled={!canInstall}>
						安装 Lyrebird
					</button>
					<button on:click={eraseDevice} disabled={!canInstall}>擦除闪存</button>
				</div>
				{#if flashErased}
					<div class="notice ok">
						<strong>闪存已擦除。</strong>
						<p>旧程序已经清掉。现在点安装。安装完成前屏幕会保持全黑。</p>
					</div>
				{/if}
				<p class="note">
					将引导程序、分区表和固件作为一个镜像写入，约需一分钟。
					擦除会清掉开发板上一次写入的程序，然后再点安装。
					{#if meta}<span class="mono">版本 {meta.version}</span>{/if}
				</p>
			{/if}

			{#if error && appPort}
				<div class="notice warn">
					<strong>此端口是运行中的开发板，不是烧录引导程序。</strong>
					<p>
						ESP32-S3 的原生 USB 会呈现两种不同设备：运行固件时的设备和 ROM 烧录引导程序。
						只有后者可以写入固件。切换到引导程序会更换 USB 设备，因此浏览器先前授权的端口会失效。
					</p>
					<p>
						请按住 BOOT 并重新插拔 USB 或重新上电，松开 BOOT 后再次连接，选择
						<span class="mono">USB JTAG/serial debug unit</span>。
					</p>
					<div class="actions">
						<button class="primary" on:click={() => connect(true)}>重新选择端口</button>
					</div>
				</div>
			{:else if error}
				<div class="notice warn">
					<strong>安装未完成。</strong>
					<p class="mono errline">{error}</p>
					{#if errorHint}<p class="errhint">{errorHint}</p>{/if}
					{#if log.length}
						<details>
							<summary>esptool 技术日志 — 共 {log.length} 行</summary>
							<pre>{log.join('\n')}</pre>
						</details>
					{/if}
					<div class="actions">
						<button class="primary" on:click={() => connect()}>选择端口并重试</button>
						<button on:click={startOver}>重新开始</button>
					</div>
				</div>
			{/if}
		</section>

		<section class="step">
			<h2><span class="num">04</span> 写入中文字体和贴纸</h2>
			<p>
				开发板已经开机、屏幕出现 PERCH 之后，用这个按钮把中文字体和鸟类贴纸写到 TF 卡。
				字体约 17 MB。全部贴纸约 2400 张，需要较长时间，可以随时取消。
			</p>
			<div class="actions">
				<button class="primary" on:click={loadCard} disabled={cardBusy}>
					{cardBusy ? '正在写入…' : '写入中文字体和贴纸'}
				</button>
				{#if cardBusy}
					<button on:click={() => cardAbort?.abort()}>取消</button>
				{/if}
			</div>
			{#if cardNote}<p class="note">{cardNote}</p>{/if}
		</section>

		<section class="step" id="wifi">
			<h2><span class="num">05</span> Wi-Fi 与云端识别服务器配置（保存到 NVS）</h2>
			<p>
				开发板将 Wi-Fi 凭据与可选的云端 BirdNET 服务器地址保存在板载 NVS 中，无需重新编译固件。
				未配置 Wi-Fi 时，开机也会自动在 240 × 240 屏幕上显示配网二维码（手机扫码连接
				<span class="mono">Perch-XXXX</span> 热点并访问 <span class="mono">http://192.168.4.1</span>；
				短按 BOOT 或触摸屏可跳过）。
			</p>
			<div class="field-grid">
				<label>
					<span>Wi-Fi 名称（仅支持 2.4 GHz）</span>
					<input
						type="text"
						bind:value={wifiSsid}
						maxlength="32"
						autocomplete="off"
						placeholder="输入 Wi-Fi SSID"
					/>
				</label>
				<label>
					<span>Wi-Fi 密码（开放网络可留空）</span>
					<input
						type="password"
						bind:value={wifiPass}
						maxlength="64"
						autocomplete="off"
						placeholder="输入密码"
					/>
				</label>
			</div>
			<div class="actions">
				<button class="primary" on:click={saveWifiToBoard} disabled={monitorBusy || cardBusy}>
					保存 Wi-Fi 到开发板
				</button>
				<button on:click={queryWifiStatus} disabled={monitorBusy || cardBusy}>
					查询当前配置
				</button>
				<button on:click={showWifiQrPortal} disabled={monitorBusy || cardBusy}>
					屏幕显示配网二维码
				</button>
				<button class="danger" on:click={clearBoardWifi} disabled={monitorBusy || cardBusy}>
					清除已保存 Wi-Fi
				</button>
			</div>

			<div class="field-grid">
				<label style="grid-column: 1 / -1;">
					<span>云端 BirdNET 服务器 URL（零室内电脑模式，可选 · 支持 Hugging Face Spaces / Cloud Run）</span>
					<input
						type="url"
						bind:value={cloudServerUrl}
						maxlength="160"
						autocomplete="off"
						placeholder="https://你的用户名-perch-birdnet.hf.space"
					/>
				</label>
			</div>
			<div class="actions">
				<button class="primary" on:click={saveCloudServer} disabled={monitorBusy || cardBusy}>
					保存云端服务器
				</button>
				<button on:click={testCloudServer} disabled={monitorBusy || cardBusy}>
					测试云端连接
				</button>
				<button on:click={clearCloudServer} disabled={monitorBusy || cardBusy}>
					清除服务器（改回局域网）
				</button>
			</div>
			<p class="note">
				配置云端 URL 后，按下 BOOT 或触摸屏会直接通过板载 ES8311 麦克风录音 3 秒并上传至云端 BirdNET v2.4 识别，无需运行室内电脑。
				部署教程见仓库 <a href="{REPO_URL}/tree/main/cloud/huggingface-space">cloud/huggingface-space</a>。
			</p>
			{#if wifiError}
				<div class="notice warn">
					<strong>配置错误</strong>
					<p class="mono errline">{wifiError}</p>
				</div>
			{/if}
			{#if wifiNote}<p class="note">{wifiNote}</p>{/if}
		</section>

		<section class="step" id="monitor">
			<h2><span class="num">06</span> 串口监视器、TF 卡与板载麦克风诊断</h2>
			<p>
				先烧录上方最新固件并正常开机（不要按住 BOOT）。打开串口监视器即可查看实时调试日志、一键诊断 TF 卡（SPI 与 1-bit SDMMC 探测）、
				格式化 TF 卡、测试 SpotPear ES8311 板载麦克风，并下载完整日志用于排障。
			</p>
			<div class="actions">
				{#if monitorOpen}
					<button on:click={disconnectMonitor}>断开串口</button>
				{:else}
					<button class="primary" on:click={() => connectMonitor(false)} disabled={monitorBusy}>
						{monitorBusy ? '正在打开串口…' : '打开串口监视器'}
					</button>
					<button on:click={() => connectMonitor(true)} disabled={monitorBusy}>
						显示全部端口
					</button>
				{/if}
				<button on:click={runCardDiagnose} disabled={monitorBusy || cardBusy}>
					诊断 TF 卡
				</button>
				<button on:click={runMicTest} disabled={monitorBusy || cardBusy}>
					测试板载麦克风 (ES8311)
				</button>
				<button
					class="danger"
					on:click={() => (formatConfirm = true)}
					disabled={monitorBusy || cardBusy}
				>
					格式化 TF 卡
				</button>
				<button on:click={rebootFromMonitor} disabled={!monitorOpen || monitorBusy}>
					重启开发板
				</button>
			</div>

			{#if formatConfirm}
				<div class="notice warn">
					<strong>确认格式化 TF 卡？</strong>
					<p>
						这会清空 TF 卡上的所有现有文件并重新创建 FAT32（≤ 32 GB）或 exFAT（&gt; 32 GB）文件系统。
						请确认已插入 TF 卡且开发板运行的是最新固件。
					</p>
					<div class="actions">
						<button class="primary" on:click={runCardFormat}>确认格式化</button>
						<button on:click={() => (formatConfirm = false)}>取消</button>
					</div>
				</div>
			{/if}

			{#if monitorError}
				<div class="notice warn">
					<strong>串口错误</strong>
					<p class="mono errline">{monitorError}</p>
				</div>
			{/if}
			{#if monitorNote}<p class="note">{monitorNote}</p>{/if}

			<div class="actions">
				<button on:click={downloadMonitorLog} disabled={!monitorLines.length}>
					下载日志 (.txt)
				</button>
				<button on:click={copyMonitorLog} disabled={!monitorLines.length}>
					{monitorCopied ? '已复制日志' : '复制日志'}
				</button>
				<button on:click={clearMonitorLog} disabled={!monitorLines.length}>清空日志</button>
			</div>

			<pre class="monitor-log" bind:this={monitorEl}>{monitorLines.length
					? monitorLines.join('\n')
					: '（尚未连接串口。点击“打开串口监视器”或“诊断 TF 卡”，然后选择运行中的开发板端口。）'}</pre>
		</section>
	{/if}

	<section class="step" id="manual">
		<h2><span class="num">07</span> 不使用 Web Serial 手动烧录</h2>
		<p>
			适用于 Safari、移动端浏览器，或 USB 选择框没有设备的情况。
			使用 <a href="https://docs.espressif.com/projects/esptool/en/latest/esp32/">esptool</a>
			（<code>pip install esptool</code>）写入同一份固件。
		</p>

		<div class="actions">
			<a
				class="button-like"
				href="{base}/firmware/{board?.image ?? 'lyrebird-spotpear-muma-1-54.bin'}"
				download
			>
				下载{board?.name ?? '固件'}
			</a>
			<button on:click={copyCommand} disabled={!manualCommand}>
				{copied ? '已复制' : '复制命令'}
			</button>
		</div>

		<pre class="command"><code>{manualCommand}</code></pre>

		<p class="note">
			在下载文件所在目录运行此命令。如果 esptool 选择了错误端口，请添加
			<code>--port /dev/ttyUSB0</code>（或 <code>COM3</code>）。如果提示权限不足，请运行
			<code>sudo usermod -aG dialout $USER</code>，然后注销并重新登录。
		</p>
	</section>

	<section class="step">
		<h2><span class="num">08</span> 操作说明</h2>
		<p>这块 1.54 寸板只有两颗可以点击的键。侧面 BOOT 是第一颗，触摸屏任意位置是第二颗。另一侧按键只负责开关电源，固件读不到它。</p>
		<p class="note">原来的三块触摸区（上一只、模式、下一只）收成这两颗键。录音流程两颗键都能用，结果页才把它们分开。</p>

		<dl class="deflist">
			<div>
				<dt>BOOT 短按</dt>
				<dd>
					在雷达页<b>开始录音</b>，再按一次停止。短于 3 秒会取消，满 30 秒自动停止。
					结果页短按回到雷达。
				</dd>
			</div>
			<div>
				<dt>触摸短按</dt>
				<dd>
					雷达、录音和识别中，与 BOOT 相同。结果页短按在合唱和独奏之间切换：
					四只鸟相互应答，或一只鸟连续鸣唱。
				</dd>
			</div>
			<div>
				<dt>电源键</dt>
				<dd>硬件锁存开关。用它开机或关机。烧录时如果屏幕不亮，先按一下电源键，再按住 BOOT 重新插拔 USB。</dd>
			</div>
		</dl>

		<p class="note">
			<b>屏幕像一台置身于鸟类参数库中的摄像机。</b>没有鸣唱时画面保持黑色。
			鸟鸣开始时会出现虚线十字，随后延伸出由圆点组成的轨迹：响处粗、弱处细，
			正在鸣唱的音符则显示为带光晕的圆点。镜头会跟随鸣唱的鸟类，并随鸣唱范围调整远近。
		</p>

		<p class="note">它展示的不是频率，而是 2423 种鸟类中谁在鸣唱、它位于参数库的什么位置，以及这首鸣唱如何展开。</p>
	</section>

	<footer>
		<div class="links">
			<a href={REPO_URL}>源代码</a>
			<a href={PARENT_PROJECT.url}>{PARENT_PROJECT.name}</a>
			<a href={ARTIST.url}>{ARTIST.name}</a>
		</div>
		<p class="note mono">variable.gallery</p>
	</footer>
</main>

<style>
	/**
	 * The page's own arrangement. Everything reusable — tokens, controls, type — is in
	 * app.css, matching the parent project's split.
	 *
	 * The rule of the ground: hairlines, not boxes. No panel here has a background, a
	 * shadow or a blur; a section is separated from the next by a 1 px rule, and the only
	 * saturated colour is `--signal` on the one live thing per state.
	 */

	/**
	 * The corpus, behind everything (see $lib/galaxy). Fixed rather than scrolling,
	 * because it is the ground the page stands on and not an illustration of any one
	 * section — the parent project's galaxy does not scroll away either.
	 *
	 * The mask is the only reason this is readable: it thins the cloud through the
	 * middle third, which is exactly where the text column is, and leaves it whole in
	 * the margins. Everything else about keeping type legible is done in the renderer's
	 * ink budget rather than here.
	 */
	.backdrop {
		position: fixed;
		inset: 0;
		z-index: 0;
		width: 100%;
		height: 100%;
		pointer-events: none;
		-webkit-mask-image: radial-gradient(
			ellipse 46% 44% at 50% 45%,
			rgba(0, 0, 0, 0.68) 0%,
			rgba(0, 0, 0, 0.85) 60%,
			#000 100%
		);
		mask-image: radial-gradient(
			ellipse 46% 44% at 50% 45%,
			rgba(0, 0, 0, 0.68) 0%,
			rgba(0, 0, 0, 0.85) 60%,
			#000 100%
		);
	}

	/* A phone has no margins for the cloud to live in, so every mark it draws lands
	   under a line of type. Same picture, less ink. */
	@media (max-width: 48rem) {
		.backdrop {
			opacity: 0.55;
		}
	}

	main {
		position: relative;
		z-index: 1;
		max-width: 46rem;
		margin: 0 auto;
		padding: clamp(2.5rem, 7vw, 5rem) 1.5rem 4rem;
	}

	/* ------------------------------------------------------------------ header -- */

	header {
		padding-bottom: 1.6rem;
		margin-bottom: 2.4rem;
		border-bottom: 1px solid var(--ink);
	}

	.titleline {
		display: flex;
		align-items: baseline;
		flex-wrap: wrap;
		gap: 0.8rem;
	}

	h1 {
		font-size: clamp(1.5rem, 4vw, 2.1rem);
		letter-spacing: 0.01em;
	}

	.badge {
		padding: 0.05rem 0.4rem;
		border: 1px solid var(--rule-strong);
		border-radius: var(--radius);
		font-family: var(--font-mono);
		font-size: 0.62rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		color: var(--ink-dim);
	}

	/* The figures line. Monospace because each item is a measurement. */
	.strap {
		display: flex;
		flex-wrap: wrap;
		gap: 0.1rem 0.5rem;
		margin: 0.7rem 0 1.4rem;
		font-family: var(--font-mono);
		font-size: 0.66rem;
		letter-spacing: 0.04em;
		color: var(--ink-faint);
	}

	.strap b {
		font-weight: 400;
		color: var(--rule-strong);
	}

	.lede {
		max-width: 40rem;
		margin: 0 0 0.8rem;
		color: var(--ink-dim);
	}

	/* ------------------------------------------------------------------- steps -- */

	.step {
		padding-bottom: 2.2rem;
		transition: opacity 220ms ease;
	}

	/* A step that is not this step's turn. Not hidden — the reader should still be able
	   to read ahead and see what is coming. */
	.step.muted {
		opacity: 0.4;
	}

	h2 {
		display: flex;
		align-items: baseline;
		gap: 0.7rem;
		margin: 0 0 0.9rem;
		padding-bottom: 0.45rem;
		border-bottom: 1px solid var(--rule);
		font-size: 0.95rem;
		letter-spacing: 0.02em;
	}

	.num {
		flex: none;
		font-family: var(--font-mono);
		font-size: 0.7rem;
		color: var(--ink-faint);
	}

	.step p {
		max-width: 40rem;
		margin: 0 0 0.9rem;
		color: var(--ink-dim);
	}

	.note {
		font-size: 0.78rem;
		color: var(--ink-faint);
	}

	.actions {
		display: flex;
		flex-wrap: wrap;
		gap: 0.5rem;
		align-items: center;
		margin-bottom: 0.9rem;
	}

	/* --------------------------------------------------------------- deflists -- */

	/* A term and what it is, ruled rather than boxed — the parent's `.deflist`. */
	.deflist {
		margin: 0 0 1rem;
		max-width: 40rem;
	}

	.deflist > div {
		display: grid;
		grid-template-columns: 7.5rem minmax(0, 1fr);
		gap: 0.2rem 1rem;
		padding: 0.55rem 0;
		border-top: 1px solid var(--rule);
	}

	.deflist > div:last-child {
		border-bottom: 1px solid var(--rule);
	}

	@media (max-width: 34rem) {
		.deflist > div {
			grid-template-columns: 1fr;
		}
	}

	.deflist dt {
		font-family: var(--font-mono);
		font-size: 0.72rem;
		color: var(--ink);
	}

	.deflist dd {
		margin: 0;
		font-size: 0.82rem;
		line-height: 1.6;
		color: var(--ink-dim);
		overflow-wrap: anywhere;
	}

	.deflist dd b {
		color: var(--ink);
		font-weight: 600;
	}

	/* -------------------------------------------------------------- progress -- */

	/* 3 px, because the bar is a readout and not a feature. */
	.bar {
		height: 3px;
		background: var(--rule);
		border-radius: 2px;
		overflow: hidden;
	}

	.bar span {
		display: block;
		height: 100%;
		background: var(--signal);
		transition: width 200ms ease;
	}

	/* --------------------------------------------------------------- notices -- */

	/* The one place a colour other than graphite appears on a block: a 2 px edge, so a
	   failed write is findable by scanning the left margin. */
	.notice {
		margin: 0 0 1rem;
		padding: 0.7rem 0 0.7rem 0.9rem;
		border-left: 2px solid var(--rule-strong);
	}

	.notice.warn {
		border-left-color: var(--warn);
	}

	.notice.ok {
		border-left-color: var(--ok);
	}

	.notice strong {
		display: block;
		font-weight: 600;
		color: var(--ink);
	}

	.notice p {
		margin: 0.25rem 0 0;
		font-size: 0.84rem;
	}

	.notice .actions {
		margin: 0.8rem 0 0;
	}

	.errline {
		color: var(--warn);
		user-select: text;
	}

	.errhint {
		margin-top: 0.6rem;
		padding-top: 0.6rem;
		border-top: 1px solid var(--rule);
		user-select: text;
	}

	/* ------------------------------------------------------------------- logs -- */

	summary {
		margin: 0.7rem 0 0;
		font-size: 0.74rem;
		color: var(--ink-faint);
		cursor: pointer;
	}

	summary:hover {
		color: var(--signal);
	}

	pre {
		max-height: 14rem;
		margin: 0.5rem 0 0;
		padding: 0.7rem 0.8rem;
		overflow: auto;
		border: 1px solid var(--rule);
		border-radius: var(--radius);
		background: var(--paper-raised);
		font-family: var(--font-mono);
		font-size: 0.7rem;
		line-height: 1.65;
		color: var(--ink-dim);
		user-select: text;
	}

	.command {
		max-height: none;
		color: var(--ink);
		white-space: pre;
	}

	.command code {
		padding: 0;
		border: 0;
		background: none;
		font-size: inherit;
	}

	.field-grid {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(14rem, 1fr));
		gap: 0.8rem 1rem;
		max-width: 40rem;
		margin-bottom: 0.9rem;
	}

	.field-grid label {
		display: flex;
		flex-direction: column;
		gap: 0.3rem;
		font-size: 0.74rem;
		color: var(--ink-dim);
	}

	.field-grid input {
		width: 100%;
		padding: 0.45rem 0.65rem;
		border: 1px solid var(--rule);
		border-radius: var(--radius);
		background: var(--paper-raised);
		color: var(--ink);
		font-size: 0.82rem;
	}

	.field-grid input:focus {
		outline: 2px solid var(--signal);
		outline-offset: 1px;
		border-color: var(--signal);
	}

	.monitor-log {
		max-height: 20rem;
		min-height: 7rem;
		white-space: pre-wrap;
		word-break: break-word;
	}

	button.danger {
		color: var(--warn);
		border-color: var(--rule);
	}

	button.danger:hover:not(:disabled) {
		border-color: var(--warn);
		background: var(--warn-soft);
		color: var(--warn);
	}

	/* ----------------------------------------------------------------- footer -- */

	footer {
		display: flex;
		flex-wrap: wrap;
		gap: 0.6rem 1.5rem;
		align-items: baseline;
		justify-content: space-between;
		margin-top: 1.5rem;
		padding-top: 1rem;
		border-top: 1px solid var(--ink);
	}

	.links {
		display: flex;
		flex-wrap: wrap;
		gap: 1.2rem;
		font-size: 0.8rem;
	}

	footer p {
		margin: 0;
		font-size: 0.7rem;
		color: var(--ink-faint);
	}
</style>
