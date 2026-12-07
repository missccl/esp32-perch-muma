import { ESPRESSIF_VID } from './installer';

export type MonitorLineHandler = (line: string) => void;
export type MonitorStateHandler = (connected: boolean, note?: string) => void;

const USB_FILTERS = [{ usbVendorId: ESPRESSIF_VID }];

function timestamp(): string {
	const now = new Date();
	const hh = String(now.getHours()).padStart(2, '0');
	const mm = String(now.getMinutes()).padStart(2, '0');
	const ss = String(now.getSeconds()).padStart(2, '0');
	return `${hh}:${mm}:${ss}`;
}

/**
 * Lightweight Web Serial monitor + command channel for a running PERCH board.
 *
 * Uses 115200 baud with DTR/RTS kept low on open so attaching the monitor does
 * not accidentally reset the ESP32-S3 or force download mode.
 */
export class SerialMonitor {
	private port: SerialPort | null = null;
	private reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
	private readTask: Promise<void> | null = null;
	private closing = false;

	isOpen(): boolean {
		return this.port !== null && !this.closing;
	}

	async open(
		showAll: boolean,
		onLine: MonitorLineHandler,
		onState: MonitorStateHandler
	): Promise<void> {
		if (!('serial' in navigator)) {
			throw new Error('請使用支援 Web Serial 的 Chrome 或 Edge 瀏覽器。');
		}
		if (this.port) {
			await this.close();
		}

		const options = showAll ? {} : { filters: USB_FILTERS };
		const port = await navigator.serial.requestPort(options);
		await port.open({ baudRate: 115200 });
		try {
			await port.setSignals({ dataTerminalReady: false, requestToSend: false });
		} catch {
			// Some USB-UART adapters do not support setSignals; continue reading anyway.
		}

		this.port = port;
		this.closing = false;
		onState(true, '串列埠已連接（115200 bps）');
		onLine(`[${timestamp()}] --- 串列埠已連接（115200 bps）`);

		this.readTask = this.pump(port, onLine, onState);
	}

	private async pump(
		port: SerialPort,
		onLine: MonitorLineHandler,
		onState: MonitorStateHandler
	): Promise<void> {
		const decoder = new TextDecoder();
		let buffer = '';
		try {
			if (!port.readable) return;
			this.reader = port.readable.getReader();
			while (!this.closing) {
				const { value, done } = await this.reader.read();
				if (done) break;
				if (!value) continue;
				buffer += decoder.decode(value, { stream: true });
				let idx = buffer.indexOf('\n');
				while (idx !== -1) {
					const raw = buffer.slice(0, idx).replace(/\r$/, '');
					buffer = buffer.slice(idx + 1);
					if (raw.length > 0) {
						onLine(`[${timestamp()}] ${raw}`);
					}
					idx = buffer.indexOf('\n');
				}
			}
		} catch (e) {
			if (!this.closing) {
				const msg = e instanceof Error ? e.message : String(e);
				onLine(`[${timestamp()}] --- 串列埠中斷：${msg}`);
			}
		} finally {
			if (buffer.trim().length > 0) {
				onLine(`[${timestamp()}] ${buffer.replace(/\r$/, '')}`);
			}
			try {
				this.reader?.releaseLock();
			} catch {
				// already released
			}
			this.reader = null;
			const wasClosing = this.closing;
			if (!wasClosing) {
				try {
					await port.close();
				} catch {
					// device already unplugged or rebooted
				}
				this.port = null;
				onState(false, '串列埠已中斷（如剛重啟開發板，可等 1 秒後重新連接）');
			}
		}
	}

	async send(command: string, onLine?: MonitorLineHandler, logLabel?: string): Promise<void> {
		if (!this.port || !this.port.writable) {
			throw new Error('串列埠尚未連接。');
		}
		const trimmed = command.trim();
		if (!trimmed) return;
		const writer = this.port.writable.getWriter();
		try {
			await writer.write(new TextEncoder().encode(`${trimmed}\n`));
			onLine?.(`[${timestamp()}] >>> ${logLabel ?? trimmed}`);
		} finally {
			writer.releaseLock();
		}
	}

	async close(onState?: MonitorStateHandler, onLine?: MonitorLineHandler): Promise<void> {
		if (!this.port) return;
		this.closing = true;
		const port = this.port;
		try {
			await this.reader?.cancel();
		} catch {
			// ignore cancel errors
		}
		if (this.readTask) {
			try {
				await this.readTask;
			} catch {
				// already handled
			}
			this.readTask = null;
		}
		try {
			await port.close();
		} catch {
			// already closed
		}
		this.port = null;
		this.closing = false;
		onLine?.(`[${timestamp()}] --- 串列埠已手動中斷`);
		onState?.(false, '串列埠已中斷');
	}
}
