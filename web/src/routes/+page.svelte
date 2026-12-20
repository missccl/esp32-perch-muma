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
			if (!res.ok) throw new Error(`韌體清單 HTTP 錯誤：${res.status}`);
			const data = (await res.json()) as FirmwareMeta;
			const candidate = data.boards?.[0];
			if (
				data.boards?.length !== 1 ||
				!candidate ||
				candidate.chipFamily !== 'ESP32-S3' ||
				candidate.chip !== 'esp32s3'
			) {
				throw new Error('韌體清單不是唯一的 SpotPear ESP32-S3 映像檔。');
			}
			meta = data;
			board = candidate;
		} catch {
			error = '韌體清單載入失敗，請重新整理頁面後重試。';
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
			return '開發板未進入下載模式。請按住 BOOT 並重新插拔 USB 或重新通電，鬆開 BOOT 後再次連接，選擇「USB JTAG/serial debug unit」。';
		}

		// Board never entered the ROM loader — auto-reset did not take. The screen
		// blanking and coming back several times during this is the reset sequence
		// working as intended, so say so: it reads like a fault and is not one.
		if (noBootloader) {
			return '開發板重設後執行了現有韌體，而沒有進入燒錄引導程式。請使用數據線並關閉其他串列埠工具，按住 BOOT 重新插拔 USB 或通電，鬆開後重試。下方 esptool 日誌可區分啟動模式錯誤與同步無回應。';
		}

		const denied = /Failed to open|Access denied|NetworkError|already open|in use/i.test(message);
		if (!denied) return '';

		const ua = navigator.userAgent;
		if (/Linux|X11/.test(ua) && !/Android/.test(ua)) {
			return 'Linux 的串列埠裝置通常屬於 dialout 群組。請執行 sudo usermod -aG dialout $USER，然後登出並重新登入，再重啟瀏覽器。同時請關閉佔用串列埠的其他工具。';
		}
		if (/Mac OS X/.test(ua)) {
			return '請關閉佔用串列埠的串列監視器或 IDE，然後重試。';
		}
		return '請關閉佔用串列埠的其他程式，然後重試。';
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
				return fail(e, '未選擇裝置。');
			}
		}

		portIds = installer.portIds();
		appPort = isEspressifAppPort(portIds);
		if (appPort) {
			// Do not even try: the reset would drop this USB device and the browser
			// would lose the handle, which looks exactly like a board rebooting
			// forever. Say what to do instead.
			error = '此連接埠對應正在執行的開發板韌體，不是燒錄引導程式。';
			errorHint = '';
			stage = 'error';
			return;
		}

		stage = 'connecting';
		try {
			device = await installer.connect(addLog);
			detected = meta ? boardForChip(device.chip, meta.boards) : null;
			if (!detected) {
				error = `不支援的晶片：${device.chip}。此韌體僅支援 ESP32-S3。`;
				stage = 'error';
				await installer.disconnect();
				return;
			}
			board = detected;
			addLog(`--- 已識別 ${detected.name}（${detected.chipFamily}）`);
			stage = 'ready';
		} catch (e) {
			await installer.disconnect();
			device = null;
			// The handle may point at a USB device that no longer exists; make the
			// next attempt pick one again rather than retry against a ghost.
			installer.forgetPort();
			fail(e, '裝置無回應，請重新插拔 USB 後重試。');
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
			fail(e, '快閃記憶體清除失敗。');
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
			if (!res.ok) throw new Error(`韌體映像檔 HTTP 錯誤：${res.status}`);
			const image = new Uint8Array(await res.arrayBuffer());
			// Pages gzips the .bin. The browser has already decoded the body, so
			// Content-Length is the compressed size and is smaller than the image.
			if (image.byteLength < 0x10000 || image[0] !== 0xe9) {
				throw new Error('下載內容不是合併的 ESP32 韌體映像檔。');
			}

			await installer.flash(board, image, (f) => (progress = f));

			stage = 'done';
		} catch (e) {
			fail(e, '韌體寫入失敗。');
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
		cardNote = '請選擇正在執行的開發板（不要按住 BOOT）';
		try {
			await writeCardAssets((message) => (cardNote = message), cardAbort.signal);
		} catch (cause) {
			cardNote = cause instanceof Error ? cause.message : '寫入失敗';
		} finally {
			cardBusy = false;
		}
	}

	function appendMonitorLine(line: string) {
		monitorLines = [...monitorLines, line].slice(-1200);
		if (line.includes('SD_DIAG_END ok=1')) {
			monitorNote = 'TF 卡檢測成功。';
		} else if (line.includes('SD_DIAG_END ok=0')) {
			monitorNote = 'TF 卡仍未掛載。可以下載日誌傳給我分析，或嘗試下方的「格式化 TF 卡」。';
		} else if (line.includes('SD_FORMAT_DONE ok=1')) {
			monitorNote = 'TF 卡格式化並重新掛載成功！';
		} else if (line.includes('SD_FORMAT_ERROR')) {
			monitorNote = 'TF 卡格式化失敗，請查看下方日誌或下載日誌分析。';
		} else if (line.includes('MIC_TEST_DONE ok=1')) {
			monitorNote = 'ES8311 板載咪高峰錄音測試成功，可在下方查看峰值 (peak) 與電平 (rms)。';
		} else if (line.includes('MIC_TEST_ERROR')) {
			monitorNote = '板載咪高峰測試失敗，請查看下方日誌。';
		} else if (line.includes('WIFI_SET_OK')) {
			wifiNote = 'Wi-Fi 已儲存到開發板 NVS，正在連接路由器…';
		} else if (line.includes('WIFI_SET_ERROR')) {
			wifiError = 'Wi-Fi 儲存失敗，請檢查名稱或密碼長度。';
		} else if (line.includes('WIFI_CLEAR_OK')) {
			wifiNote = '已清除 NVS 中的 Wi-Fi 設定，開發板螢幕已顯示配網二維碼。';
		} else if (line.includes('WIFI_PORTAL_STARTED')) {
			wifiNote = '開發板螢幕已顯示配網二維碼，請用手機掃碼或連接螢幕提示的熱點。';
		} else if (line.includes('link: ip=')) {
			const ip = line.split('link: ip=')[1]?.trim();
			if (ip) wifiNote = `開發板已連上 Wi-Fi，IP：${ip}（區域網絡位址 perch.local:8765）`;
		} else if (line.includes('SERVER_SET_OK cleared')) {
			wifiNote = '已還原預設雲端伺服器。';
		} else if (line.includes('SERVER_SET_OK url=')) {
			const url = line.split('SERVER_SET_OK url=')[1]?.trim();
			wifiNote = `雲端識別伺服器已儲存到 NVS：${url}`;
		} else if (line.includes('SERVER_SET_ERROR')) {
			wifiError = '伺服器 URL 無效（必須以 https:// 或 http:// 開頭）。';
		} else if (line.includes('CLOUD_TEST_OK')) {
			wifiNote = '雲端 BirdNET 伺服器連接成功（HTTP 200）！可以拔掉 USB 去花園使用了。';
		} else if (line.includes('CLOUD_TEST_ERROR')) {
			wifiError = `雲端測試失敗：${line.split('CLOUD_TEST_ERROR')[1]?.trim() ?? '請查看下方日誌'}`;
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
					: `無法開啟串列埠：${message}`;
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
			wifiError = '請先輸入 2.4 GHz Wi-Fi 名稱（SSID）。';
			return;
		}
		const ssidBytes = new TextEncoder().encode(ssid);
		const passBytes = new TextEncoder().encode(wifiPass);
		if (ssidBytes.length > 32) {
			wifiError = 'Wi-Fi 名稱超過 32 位元組限制。';
			return;
		}
		if (passBytes.length > 64) {
			wifiError = 'Wi-Fi 密碼超過 64 位元組限制。';
			return;
		}
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在將 Wi-Fi 寫入開發板 NVS…';
		try {
			const cmd = `PERCH_WIFI_SET ${encodeHex(ssid)} ${encodeHex(wifiPass)}`;
			await monitor.send(cmd, appendMonitorLine, `PERCH_WIFI_SET ssid=${ssid} (密碼已隱藏)`);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '傳送 Wi-Fi 設定失敗。';
		}
	}

	async function queryWifiStatus() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在查詢開發板 Wi-Fi 狀態（結果見下方串列日誌）…';
		try {
			await monitor.send('PERCH_WIFI_GET', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '查詢 Wi-Fi 狀態失敗。';
		}
	}

	async function showWifiQrPortal() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在切換到螢幕配網二維碼模式…';
		try {
			await monitor.send('PERCH_WIFI_PORTAL', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '啟動配網二維碼失敗。';
		}
	}

	async function clearBoardWifi() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在清除開發板已儲存的 Wi-Fi…';
		try {
			await monitor.send('PERCH_WIFI_CLEAR', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '清除 Wi-Fi 設定失敗。';
		}
	}

	async function saveCloudServer() {
		wifiError = '';
		wifiNote = '';
		const url = cloudServerUrl.trim().replace(/\/+$/, '');
		if (!url) {
			wifiError = '請輸入雲端伺服器 URL（例如 https://你的用戶名稱-perch-birdnet.hf.space）。';
			return;
		}
		if (!/^https?:\/\//i.test(url)) {
			wifiError = '伺服器位址必須以 https:// 或 http:// 開頭。';
			return;
		}
		if (new TextEncoder().encode(url).length > 160) {
			wifiError = '伺服器位址超過 160 位元組限制。';
			return;
		}
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在將雲端伺服器位址寫入開發板 NVS…';
		try {
			await monitor.send(
				`PERCH_SERVER_SET ${encodeHex(url)}`,
				appendMonitorLine,
				`PERCH_SERVER_SET url=${url}`
			);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '儲存雲端伺服器位址失敗。';
		}
	}

	async function clearCloudServer() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在還原預設雲端伺服器…';
		try {
			await monitor.send('PERCH_SERVER_SET -', appendMonitorLine);
			cloudServerUrl = '';
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '還原預設雲端伺服器失敗。';
		}
	}

	async function testCloudServer() {
		wifiError = '';
		if (!(await ensureMonitorOpen())) return;
		wifiNote = '正在透過開發板 Wi-Fi 測試雲端伺服器 /health（若 Space 正在喚醒可能需要 15–30 秒）…';
		try {
			await monitor.send('PERCH_CLOUD_TEST', appendMonitorLine);
		} catch (e) {
			wifiError = e instanceof Error ? e.message : '傳送雲端測試指令失敗。';
		}
	}

	async function runCardDiagnose() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在取得裝置資訊並診斷 TF 卡…';
		try {
			await monitor.send('PERCH_INFO', appendMonitorLine);
			await monitor.send('PERCH_SD_DIAG', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '傳送診斷指令失敗。';
		}
	}

	async function runCardFormat() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在格式化 TF 卡（FAT32/exFAT），請不要拔掉 USB 或 TF 卡…';
		try {
			await monitor.send('PERCH_SD_FORMAT', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '傳送格式化指令失敗。';
		}
	}

	async function runMicTest() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '正在透過板載 ES8311 咪高峰錄音 1 秒（48 kHz）…';
		try {
			await monitor.send('PERCH_MIC_TEST', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '傳送咪高峰測試指令失敗。';
		}
	}

	async function rebootFromMonitor() {
		monitorError = '';
		formatConfirm = false;
		if (!(await ensureMonitorOpen())) return;
		monitorNote = '已傳送重啟指令，開發板重啟後可能需要重新點擊「開啟串列監視器」。';
		try {
			await monitor.send('PERCH_REBOOT', appendMonitorLine);
		} catch (e) {
			monitorError = e instanceof Error ? e.message : '傳送重啟指令失敗。';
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
			<span>ESP32-S3R8 · 8 MB PSRAM · 16 MB 快閃記憶體</span><b>/</b>
			<span>2423 種鳥類 · 12724 個音節</span><b>/</b>
			<span>22.05 kHz 裝置端即時合成</span><b>/</b>
			<span>中文字體與貼紙存於 TF 卡</span>
		</p>

		<p class="lede">
			口袋裡的黎明合唱。裝置使用 Mindlin–Laje 鳥類鳴管物理模型，即時合成
			2423 種鳥類的鳴唱，與<a href={PARENT_PROJECT.url}>{PARENT_PROJECT.name}</a>使用相同的振盪器。
			不儲存錄音：每個音符都由氣囊壓力與鳴管張力這兩個真實鳥類也會控制的參數計算而來。
		</p>
		<p class="lede">
			開機後螢幕亮起並顯示白色 PERCH，然後進入雷達。側面 BOOT 開始或停止錄音，輕觸螢幕切換合唱與獨奏。
			這塊板以側面 BOOT 和觸控螢幕兩顆按鍵操作。連接 SpotPear 1.54 吋開發板，即可從此頁面燒錄。
		</p>

		<p class="note">開發板為 240 × 240 ST7789 螢幕。側面 BOOT 與觸控螢幕為兩顆操作按鍵；另一側是硬件電源鍵。</p>
	</header>

	{#if !supported}
		<div class="notice warn">
			<strong>此瀏覽器無法存取 USB 裝置。</strong>
			<p>
				需要支援 Web Serial 的瀏覽器。請使用新版 Chrome、Edge 或 Opera；
				Safari 和流動裝置瀏覽器不支援。亦可使用下方手動燒錄方式寫入同一韌體。
			</p>
		</div>
	{:else}
		<section class="step" class:muted={stage !== 'idle' && stage !== 'connecting'}>
			<h2><span class="num">01</span> 連接裝置</h2>

			{#if device}
				<dl class="deflist">
					<div><dt>晶片</dt><dd class="mono">{device.chip}</dd></div>
					<div><dt>MAC 位址</dt><dd class="mono">{device.mac}</dd></div>
					<div><dt>USB</dt><dd class="mono">{device.port}</dd></div>
					<div><dt>開發板</dt><dd>{detected?.name ?? '未識別'}</dd></div>
				</dl>
			{:else}
				<p>請使用 USB 數據線連接開發板。裝置透過 ESP32-S3 原生 USB 燒錄，選擇視窗會篩選樂鑫裝置。</p>
				<div class="actions">
					<button class="primary" on:click={() => connect()} disabled={stage === 'connecting'}>
						{stage === 'connecting' ? '正在連接…' : '連接裝置'}
					</button>
					<button on:click={() => connect(true)} disabled={stage === 'connecting'}>
						顯示全部連接埠
					</button>
				</div>
				<p class="note">
					<b>下載模式：</b>按住 <b>BOOT</b> 並重新插拔 USB 或重新通電，然後鬆開 BOOT。
					點擊「連接裝置」，選擇 <span class="mono">USB JTAG/serial debug unit</span>。
				</p>
				<p class="note">如果之後重新燒錄時無法自動進入引導程式，請重複上述 BOOT 操作。正常使用時不要按住 BOOT。</p>
			{/if}
		</section>

		<section class="step">
			<h2><span class="num">02</span> 選擇開發板</h2>
			<p>這裡僅提供適用於 SpotPear ESP32-S3-AI-1.54-MUMA 的 ESP32-S3 韌體。連接時會先讀取晶片，晶片與韌體相符後才能安裝。</p>
			<div class="actions">
				{#each meta?.boards ?? [] as b (b.id)}
					<button class:on={board?.id === b.id} on:click={() => (board = b)}>
						{b.name}
					</button>
				{/each}
			</div>
			{#if mismatch && detected}
				<div class="notice warn">
					<strong>偵測到不同的開發板。</strong>
					<p>晶片為 {detected.chipFamily}，與所選韌體不相符。只有晶片與韌體相符後才能安裝。</p>
				</div>
			{/if}
		</section>

		<section class="step" class:muted={!device}>
			<h2><span class="num">03</span> 安裝韌體</h2>

			{#if stage === 'flashing'}
				<div class="bar"><span style="width: {Math.round(progress * 100)}%"></span></div>
				<p class="note mono">正在寫入韌體 — {Math.round(progress * 100)} %</p>
			{:else if stage === 'done'}
				<div class="notice ok">
					<strong>安裝完成。</strong>
					<p>螢幕應亮起並顯示白色 PERCH。如果仍然全黑，請拔掉 USB，按電源鍵再開機。按住 BOOT 會停在下載模式。</p>
				</div>
				<div class="actions"><button on:click={startOver}>燒錄另一塊開發板</button></div>
			{:else if stage === 'erasing'}
				<p class="note">正在清除整片快閃記憶體。請不要拔掉 USB。清除後螢幕會全黑，需要立即重新安裝。</p>
			{:else}
				<div class="actions">
					<button class="primary" on:click={install} disabled={!canInstall}>
						安裝 Lyrebird
					</button>
					<button on:click={eraseDevice} disabled={!canInstall}>清除快閃記憶體</button>
				</div>
				{#if flashErased}
					<div class="notice ok">
						<strong>快閃記憶體已清除。</strong>
						<p>舊程式已經清除。現在點擊安裝。安裝完成前螢幕會保持全黑。</p>
					</div>
				{/if}
				<p class="note">
					將引導程式、分區表和韌體作為單一映像檔寫入，約需一分鐘。
					清除會清掉開發板上一次寫入的程式，然後再點擊安裝。
					{#if meta}<span class="mono">版本 {meta.version}</span>{/if}
				</p>
			{/if}

			{#if error && appPort}
				<div class="notice warn">
					<strong>此連接埠是執行中的開發板，不是燒錄引導程式。</strong>
					<p>
						ESP32-S3 的原生 USB 會呈現兩種不同裝置：執行韌體時的裝置和 ROM 燒錄引導程式。
						只有後者可以寫入韌體。切換到引導程式會更換 USB 裝置，因此瀏覽器先前授權的連接埠會失效。
					</p>
					<p>
						請按住 BOOT 並重新插拔 USB 或重新通電，鬆開 BOOT 後再次連接，選擇
						<span class="mono">USB JTAG/serial debug unit</span>。
					</p>
					<div class="actions">
						<button class="primary" on:click={() => connect(true)}>重新選擇連接埠</button>
					</div>
				</div>
			{:else if error}
				<div class="notice warn">
					<strong>安裝未完成。</strong>
					<p class="mono errline">{error}</p>
					{#if errorHint}<p class="errhint">{errorHint}</p>{/if}
					{#if log.length}
						<details>
							<summary>esptool 技術日誌 — 共 {log.length} 行</summary>
							<pre>{log.join('\n')}</pre>
						</details>
					{/if}
					<div class="actions">
						<button class="primary" on:click={() => connect()}>選擇連接埠並重試</button>
						<button on:click={startOver}>重新開始</button>
					</div>
				</div>
			{/if}
		</section>

		<section class="step">
			<h2><span class="num">04</span> 寫入中文字體和貼紙</h2>
			<p>
				開發板已經開機、螢幕出現 PERCH 之後，用這個按鈕把中文字體和繁體中文鳥類貼紙寫入 TF 卡。
				字體約 17 MB。全部貼紙約 2400 張，需要較長時間，可隨時取消（已寫入的檔案會保留，下次可續傳）。
			</p>
			<div class="actions">
				<button class="primary" on:click={loadCard} disabled={cardBusy}>
					{cardBusy ? '正在寫入…' : '寫入中文字體和貼紙'}
				</button>
				{#if cardBusy}
					<button on:click={() => cardAbort?.abort()}>取消</button>
				{/if}
			</div>
			{#if cardNote}<p class="note">{cardNote}</p>{/if}
		</section>

		<section class="step" id="wifi">
			<h2><span class="num">05</span> Wi-Fi 與雲端識別伺服器設定（儲存到 NVS）</h2>
			<p>
				開發板會將 Wi-Fi 憑證及自訂雲端 BirdNET 伺服器位址儲存於板載 NVS 中，無需重新編譯韌體。
				未設定 Wi-Fi 時，開機亦會自動在 240 × 240 螢幕上顯示配網二維碼（手機掃碼連接
				<span class="mono">Perch-XXXX</span> 熱點並瀏覽 <span class="mono">http://192.168.4.1</span>；
				短按 BOOT 或輕觸螢幕可略過）。在待機或結果畫面快速連按 BOOT 三次亦可開啟配網。
			</p>
			<div class="field-grid">
				<label>
					<span>Wi-Fi 名稱（僅支援 2.4 GHz）</span>
					<input
						type="text"
						bind:value={wifiSsid}
						maxlength="32"
						autocomplete="off"
						placeholder="輸入 Wi-Fi SSID"
					/>
				</label>
				<label>
					<span>Wi-Fi 密碼（開放網絡可留空）</span>
					<input
						type="password"
						bind:value={wifiPass}
						maxlength="64"
						autocomplete="off"
						placeholder="輸入密碼"
					/>
				</label>
			</div>
			<div class="actions">
				<button class="primary" on:click={saveWifiToBoard} disabled={monitorBusy || cardBusy}>
					儲存 Wi-Fi 到開發板
				</button>
				<button on:click={queryWifiStatus} disabled={monitorBusy || cardBusy}>
					查詢目前設定
				</button>
				<button on:click={showWifiQrPortal} disabled={monitorBusy || cardBusy}>
					螢幕顯示配網二維碼
				</button>
				<button class="danger" on:click={clearBoardWifi} disabled={monitorBusy || cardBusy}>
					清除已儲存 Wi-Fi
				</button>
			</div>

			<div class="field-grid">
				<label style="grid-column: 1 / -1;">
					<span>自訂雲端 BirdNET 伺服器 URL（只需在更換伺服器時設定）</span>
					<input
						type="url"
						bind:value={cloudServerUrl}
						maxlength="160"
						autocomplete="off"
						placeholder="https://你的用戶名稱-perch-birdnet.hf.space"
					/>
				</label>
			</div>
			<div class="actions">
				<button class="primary" on:click={saveCloudServer} disabled={monitorBusy || cardBusy}>
					儲存雲端伺服器
				</button>
				<button on:click={testCloudServer} disabled={monitorBusy || cardBusy}>
					測試雲端連接
				</button>
				<button on:click={clearCloudServer} disabled={monitorBusy || cardBusy}>
					還原預設伺服器
				</button>
			</div>
			<p class="note">
				預設伺服器為 <span class="mono">https://huggingfaced-chan-perch-zh.hf.space</span>。
				按下 BOOT 或觸控螢幕會透過板載 ES8311 咪高峰錄音 3 秒並上傳至雲端 BirdNET v2.4 識別，無需運行室內電腦。
				部署教學見儲存庫 <a href="{REPO_URL}/tree/main/cloud/huggingface-space">cloud/huggingface-space</a>。
			</p>
			{#if wifiError}
				<div class="notice warn">
					<strong>設定錯誤</strong>
					<p class="mono errline">{wifiError}</p>
				</div>
			{/if}
			{#if wifiNote}<p class="note">{wifiNote}</p>{/if}
		</section>

		<section class="step" id="monitor">
			<h2><span class="num">06</span> 串列監視器、TF 卡與板載咪高峰診斷</h2>
			<p>
				先燒錄上方最新韌體並正常開機（不要按住 BOOT）。開啟串列監視器即可查看即時除錯日誌、一鍵診斷 TF 卡（SPI 與 1-bit SDMMC 偵測）、
				格式化 TF 卡、測試 SpotPear ES8311 板載咪高峰，並下載完整日誌作排錯之用。
			</p>
			<div class="actions">
				{#if monitorOpen}
					<button on:click={disconnectMonitor}>中斷串列連接</button>
				{:else}
					<button class="primary" on:click={() => connectMonitor(false)} disabled={monitorBusy}>
						{monitorBusy ? '正在開啟串列埠…' : '開啟串列監視器'}
					</button>
					<button on:click={() => connectMonitor(true)} disabled={monitorBusy}>
						顯示全部連接埠
					</button>
				{/if}
				<button on:click={runCardDiagnose} disabled={monitorBusy || cardBusy}>
					診斷 TF 卡
				</button>
				<button on:click={runMicTest} disabled={monitorBusy || cardBusy}>
					測試板載咪高峰 (ES8311)
				</button>
				<button
					class="danger"
					on:click={() => (formatConfirm = true)}
					disabled={monitorBusy || cardBusy}
				>
					格式化 TF 卡
				</button>
				<button on:click={rebootFromMonitor} disabled={!monitorOpen || monitorBusy}>
					重啟開發板
				</button>
			</div>

			{#if formatConfirm}
				<div class="notice warn">
					<strong>確認格式化 TF 卡？</strong>
					<p>
						這會清空 TF 卡上的所有現有檔案並重新建立 FAT32（≤ 32 GB）或 exFAT（&gt; 32 GB）檔案系統。
						請確認已插入 TF 卡且開發板執行的是最新韌體。
					</p>
					<div class="actions">
						<button class="primary" on:click={runCardFormat}>確認格式化</button>
						<button on:click={() => (formatConfirm = false)}>取消</button>
					</div>
				</div>
			{/if}

			{#if monitorError}
				<div class="notice warn">
					<strong>串列埠錯誤</strong>
					<p class="mono errline">{monitorError}</p>
				</div>
			{/if}
			{#if monitorNote}<p class="note">{monitorNote}</p>{/if}

			<div class="actions">
				<button on:click={downloadMonitorLog} disabled={!monitorLines.length}>
					下載日誌 (.txt)
				</button>
				<button on:click={copyMonitorLog} disabled={!monitorLines.length}>
					{monitorCopied ? '已複製日誌' : '複製日誌'}
				</button>
				<button on:click={clearMonitorLog} disabled={!monitorLines.length}>清空日誌</button>
			</div>

			<pre class="monitor-log" bind:this={monitorEl}>{monitorLines.length
					? monitorLines.join('\n')
					: '（尚未連接串列埠。點擊「開啟串列監視器」或「診斷 TF 卡」，然後選擇執行中的開發板連接埠。）'}</pre>
		</section>
	{/if}

	<section class="step" id="manual">
		<h2><span class="num">07</span> 不使用 Web Serial 手動燒錄</h2>
		<p>
			適用於 Safari、流動裝置瀏覽器，或 USB 選擇視窗沒有顯示裝置的情況。
			使用 <a href="https://docs.espressif.com/projects/esptool/en/latest/esp32/">esptool</a>
			（<code>pip install esptool</code>）寫入同一份韌體。
		</p>

		<div class="actions">
			<a
				class="button-like"
				href="{base}/firmware/{board?.image ?? 'lyrebird-spotpear-muma-1-54.bin'}"
				download
			>
				下載{board?.name ?? '韌體'}
			</a>
			<button on:click={copyCommand} disabled={!manualCommand}>
				{copied ? '已複製' : '複製指令'}
			</button>
		</div>

		<pre class="command"><code>{manualCommand}</code></pre>

		<p class="note">
			在下載檔案所在目錄執行此指令。如果 esptool 選擇了錯誤連接埠，請加入
			<code>--port /dev/ttyUSB0</code>（或 <code>COM3</code>）。如果提示權限不足，請執行
			<code>sudo usermod -aG dialout $USER</code>，然後登出並重新登入。
		</p>
	</section>

	<section class="step">
		<h2><span class="num">08</span> 操作說明</h2>
		<p>這塊 1.54 吋板只有兩顆可按的鍵。側面 BOOT 是第一顆，觸控螢幕任意位置是第二顆。另一側按鍵只負責開關電源，韌體無法讀取它。</p>
		<p class="note">原來的三塊觸控區（上一隻、模式、下一隻）整合為這兩顆鍵。錄音流程兩顆鍵都可使用，結果頁才會區分兩者功能。</p>

		<dl class="deflist">
			<div>
				<dt>BOOT 短按</dt>
				<dd>
					在雷達頁<b>開始錄音</b>，再按一次停止。短於 3 秒會取消，滿 30 秒自動停止。
					結果頁短按返回雷達。
				</dd>
			</div>
			<div>
				<dt>輕觸螢幕</dt>
				<dd>
					在雷達、錄音和識別中，與 BOOT 相同。結果頁短按可在合唱與獨奏之間切換：
					四隻鳥互相應答，或一隻鳥連續鳴唱。
				</dd>
			</div>
			<div>
				<dt>電源鍵</dt>
				<dd>硬件鎖存開關。用它開機或關機。燒錄時如果螢幕不亮，請先按一下電源鍵，再按住 BOOT 重新插拔 USB。</dd>
			</div>
		</dl>

		<p class="note">
			<b>螢幕就像一台置身於鳥類參數庫中的攝影機。</b>沒有鳴唱時畫面保持黑色。
			鳥鳴開始時會出現虛線十字，隨後延伸出由圓點組成的軌跡：響亮處粗、輕弱處細，
			正在鳴唱的音符則顯示為帶光暈的圓點。鏡頭會跟隨鳴唱的鳥類，並隨鳴唱範圍調整遠近。
		</p>

		<p class="note">它展示的不是頻率，而是 2423 種鳥類中誰在鳴唱、它位於參數庫的什麼位置，以及這首鳴唱如何展開。</p>
	</section>

	<footer>
		<div class="links">
			<a href={REPO_URL}>原始碼</a>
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
