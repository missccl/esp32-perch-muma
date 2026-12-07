import { base } from '$app/paths';

const STICKER_SNAPSHOT = 'fb4463b12e2d93c7dfc4335a1fc92203fb9173df';
const STICKER_ROOT = `https://cdn.jsdelivr.net/gh/alchaincyf/huashu-bird-sticker@${STICKER_SNAPSHOT}`;
const RAW_ROOT = `https://raw.githubusercontent.com/alchaincyf/huashu-bird-sticker/${STICKER_SNAPSHOT}`;
const CHUNK = 2048;

type StickerRow = {
	scientificName?: string;
	scientific?: string;
	en?: string;
	zh?: string;
	file?: string;
	path?: string;
	sticker?: string;
};

type SpeciesRow = {
	scientificName?: string;
	scientific?: string;
	zh?: string | { pinyin?: string };
	zhHans?: string;
	authority?: string;
	names?: {
		en?: string;
		'zh-Hant'?: string;
		'zh-Hans'?: string;
	};
};

export type AssetProgress = (message: string) => void;

function crc32(data: Uint8Array): number {
	let crc = 0xffffffff;
	for (const byte of data) {
		crc ^= byte;
		for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
	}
	return (crc ^ 0xffffffff) >>> 0;
}

function hex8(value: number): string {
	return value.toString(16).padStart(8, '0');
}

function safeName(scientific: string): string {
	return scientific.replace(/[^A-Za-z0-9_.-]+/g, '_');
}

async function fetchJson<T>(url: string, label: string): Promise<T> {
	const response = await fetch(url);
	if (!response.ok) {
		throw new Error(`${label}下載失敗（HTTP ${response.status}）`);
	}
	const text = await response.text();
	try {
		return JSON.parse(text) as T;
	} catch {
		throw new Error(`${label}格式錯誤（非有效 JSON）`);
	}
}

async function readLine(reader: ReadableStreamDefaultReader<Uint8Array>, timeoutMs: number): Promise<string> {
	const decoder = new TextDecoder();
	let text = '';
	const deadline = Date.now() + timeoutMs;
	while (!text.includes('\n')) {
		const remaining = deadline - Date.now();
		if (remaining <= 0) throw new Error('開發板沒有回應');
		const result = await Promise.race([
			reader.read(),
			new Promise<never>((_, reject) => setTimeout(() => reject(new Error('開發板沒有回應')), remaining))
		]);
		if (result.done) throw new Error('串列埠已關閉');
		text += decoder.decode(result.value, { stream: true });
	}
	return text.slice(0, text.indexOf('\n')).replace(/\r$/, '');
}

async function sendFile(
	reader: ReadableStreamDefaultReader<Uint8Array>,
	writer: WritableStreamDefaultWriter<Uint8Array>,
	name: string,
	data: Uint8Array,
	onProgress: AssetProgress,
	label?: string
): Promise<void> {
	const encoder = new TextEncoder();
	const fileCrc = crc32(data);
	await writer.write(encoder.encode(`FONT_BEGIN ${name} ${data.length} ${hex8(fileCrc)}\n`));
	const ready = await readLine(reader, 15000);
	if (!ready.startsWith('FONT_READY')) throw new Error(ready || '開發板拒絕了這個檔案');
	let offset = 0;
	while (offset < data.length) {
		const chunk = data.subarray(offset, Math.min(offset + CHUNK, data.length));
		await writer.write(chunk);
		await writer.write(encoder.encode(`${hex8(crc32(chunk))}\n`));
		const ack = await readLine(reader, 15000);
		if (ack.startsWith('FONT_RETRY')) continue;
		if (!ack.startsWith('FONT_ACK')) throw new Error(ack || '寫入中斷');
		offset += chunk.length;
		onProgress(`${label ?? name} ${Math.round((offset / data.length) * 100)}%`);
	}
	await writer.write(encoder.encode('FONT_END\n'));
	const done = await readLine(reader, 15000);
	if (!done.startsWith('FONT_DONE')) throw new Error(done || '檔案未寫入完成');
}

function rgb565(image: ImageData): Uint8Array {
	const out = new Uint8Array(224 * 224 * 2);
	let pixel = 0;
	for (let y = 0; y < 224; y++) {
		for (let x = 0; x < 224; x++) {
			const i = (y * 224 + x) * 4;
			const value =
				(((image.data[i] >> 3) & 0x1f) << 11) |
				(((image.data[i + 1] >> 2) & 0x3f) << 5) |
				((image.data[i + 2] >> 3) & 0x1f);
			out[pixel++] = value & 0xff;
			out[pixel++] = value >> 8;
		}
	}
	return out;
}

async function stickerBytes(url: string): Promise<Uint8Array> {
	const response = await fetch(url);
	if (!response.ok) throw new Error(`貼紙下載失敗 ${response.status}`);
	const bitmap = await createImageBitmap(await response.blob());
	const canvas = document.createElement('canvas');
	canvas.width = 224;
	canvas.height = 224;
	const context = canvas.getContext('2d');
	if (!context) throw new Error('無法轉換貼紙');
	context.fillStyle = '#000';
	context.fillRect(0, 0, 224, 224);
	const scale = Math.min(224 / bitmap.width, 224 / bitmap.height);
	const width = bitmap.width * scale;
	const height = bitmap.height * scale;
	context.drawImage(bitmap, (224 - width) / 2, (224 - height) / 2, width, height);
	return rgb565(context.getImageData(0, 0, 224, 224));
}

function metaText(
	scientific: string,
	index: number,
	mapVersion: string,
	stickerCrc: string,
	zh: string,
	en: string,
	authority: string
): Uint8Array {
	const body = [
		'formatVersion=1',
		`mapVersion=${mapVersion}`,
		`speciesIndex=${index}`,
		`stickerCrc=${stickerCrc}`,
		`scientific=${scientific}`,
		`matchScientific=${scientific}`,
		`zh=${zh || scientific}`,
		`en=${en || scientific}`,
		`authority=${authority || 'unknown'}`,
		'length=暫無資料',
		'mass=暫無資料',
		'months=暫無資料',
		'places=暫無資料',
		'recordCutoff=暫無資料',
		'recordBasis=暫無資料',
		'stickerCredit=花叔鳥類貼紙',
		'dataCredit=暫無資料',
		'sourceCredit=暫無資料'
	].join('\n');
	return new TextEncoder().encode(body + '\n');
}

function cleanTraditionalName(name: string): string {
	return name.replace(/\(共鳥\)/g, '䳍').replace(/〔[^〕]*〕/g, '').trim();
}

function pickTraditionalName(info: SpeciesRow | undefined, row: StickerRow, scientific: string): string {
	const hant = info?.names?.['zh-Hant']?.trim();
	if (hant) return cleanTraditionalName(hant);
	const hans = info?.names?.['zh-Hans']?.trim();
	if (hans) return hans;
	if (typeof info?.zh === 'string' && info.zh.trim()) return info.zh.trim();
	if (info?.zhHans?.trim()) return info.zhHans.trim();
	if (row.zh?.trim()) return row.zh.trim();
	return scientific;
}

export async function writeCardAssets(onProgress: AssetProgress, signal: AbortSignal): Promise<void> {
	if (!('serial' in navigator)) throw new Error('請使用 Chrome 或 Edge 瀏覽器');
	const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a }] });
	await port.open({ baudRate: 115200 });
	await port.setSignals({ dataTerminalReady: false, requestToSend: false });
	const reader = port.readable!.getReader();
	const writer = port.writable!.getWriter();
	try {
		onProgress('等待開發板啟動…');
		const deadline = Date.now() + 20000;
		let sawReady = false;
		try {
			while (Date.now() < deadline) {
				if (signal.aborted) throw new Error('已取消');
				const line = await readLine(reader, Math.max(500, deadline - Date.now()));
				if (line.includes('PERCH_READY')) {
					sawReady = true;
					break;
				}
			}
		} catch (error) {
			if (error instanceof Error && error.message === '已取消') throw error;
			throw new Error('開發板沒有啟動。請拔掉 USB，按電源鍵開機，再試一次');
		}
		if (!sawReady) throw new Error('開發板沒有啟動。請拔掉 USB，按電源鍵開機，再試一次');
		await writer.write(new TextEncoder().encode('PERCH_ASSET\n'));
		let entered = '';
		while (!entered.includes('FONT_RECEIVER_READY')) {
			entered = await readLine(reader, 15000);
			if (entered.includes('FONT_ERROR')) throw new Error(entered);
		}

		for (const filename of ['NotoSansSC.ttf', 'OFL.txt']) {
			if (signal.aborted) throw new Error('已取消');
			onProgress(`正在下載 ${filename}…`);
			const response = await fetch(`${base}/assets/fonts/${filename}`);
			if (!response.ok) throw new Error(`${filename} 下載失敗（HTTP ${response.status}）`);
			await sendFile(reader, writer, filename, new Uint8Array(await response.arrayBuffer()), onProgress);
		}

		onProgress('正在下載貼紙清單與繁體鳥名資料…');
		const catalog = await fetchJson<
			StickerRow[] | { stickers?: StickerRow[]; entries?: StickerRow[] }
		>(`${STICKER_ROOT}/data/stickers.json`, '貼紙清單');
		const rows: StickerRow[] = Array.isArray(catalog)
			? catalog
			: catalog.stickers ?? catalog.entries ?? [];

		const speciesPayload = await fetchJson<
			SpeciesRow[] | { species?: SpeciesRow[]; entries?: SpeciesRow[] }
		>(`${RAW_ROOT}/data/species.json`, '物種資料').catch(() => [] as SpeciesRow[]);
		const speciesRows: SpeciesRow[] = Array.isArray(speciesPayload)
			? speciesPayload
			: speciesPayload.species ?? speciesPayload.entries ?? [];
		const speciesByName = new Map<string, SpeciesRow>();
		for (const row of speciesRows) {
			const key = (row.scientificName ?? row.scientific ?? '').toLowerCase();
			if (key) speciesByName.set(key, row);
		}

		const map = await fetchJson<{
			mapVersion: string;
			entries?: Array<{ scientificName: string; speciesIndex: number }>;
		}>(`${base}/assets/species-map.json`, '物種對照表');
		const indexByName = new Map<string, number>();
		for (const entry of map.entries ?? []) {
			indexByName.set(String(entry.scientificName).toLowerCase(), entry.speciesIndex);
		}

		let written = 0;
		const total = rows.length;
		for (const row of rows) {
			if (signal.aborted) throw new Error('已取消');
			const scientific = row.scientificName ?? row.scientific ?? '';
			const file = row.file ?? row.path ?? row.sticker ?? '';
			if (!scientific || !file) continue;
			const directory = safeName(scientific);
			let pixels: Uint8Array;
			try {
				pixels = await stickerBytes(`${STICKER_ROOT}/${file.replace(/^\//, '')}`);
			} catch (error) {
				onProgress(`[${written}/${total}] ${scientific} 跳過：${error instanceof Error ? error.message : '失敗'}`);
				continue;
			}
			const info = speciesByName.get(scientific.toLowerCase());
			const index = indexByName.get(scientific.toLowerCase()) ?? -1;
			const zhName = pickTraditionalName(info, row, scientific);
			const enName = info?.names?.en?.trim() || row.en?.trim() || scientific;
			const progressLabel = `[${written + 1}/${total}] ${zhName}`;
			await sendFile(reader, writer, `birds/${directory}/sticker.rgb565`, pixels, onProgress, progressLabel);
			await sendFile(
				reader,
				writer,
				`birds/${directory}/meta.txt`,
				metaText(
					scientific,
					index,
					map.mapVersion,
					hex8(crc32(pixels)),
					zhName,
					enName,
					info?.authority ?? 'unknown'
				),
				onProgress,
				progressLabel
			);
			written += 1;
		}
		await writer.write(new TextEncoder().encode('ASSET_END\n'));
		onProgress(`寫入完成，共 ${written} 張貼紙（繁體中文資料）。開發板即將重啟。`);
	} finally {
		try { reader.releaseLock(); } catch { /* already released */ }
		try { writer.releaseLock(); } catch { /* already released */ }
		await port.close();
	}
}
