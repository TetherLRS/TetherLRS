// Text conversation with a TetherLRS Tx over a Web Serial style port (browser, Tauri bridge or demo).

const encoder = new TextEncoder();

export class DeviceLink {
  private reader?: ReadableStreamDefaultReader<Uint8Array>;
  private decoder = new TextDecoder();
  private buf = '';
  private lastRxMs = 0;
  private reading?: Promise<void>;
  private listeners = new Set<(text: string) => void>();
  private byteListeners = new Set<(bytes: Uint8Array) => void>();
  private raw: number[] = []; // the same bytes undecoded, for a receiver's binary MAVLink answer
  isOpen = false;
  baudRate = 0;
  onLost?: () => void; // the port went away without close(): unplugged

  constructor(readonly port: SerialPort) {}

  async open(baudRate: number): Promise<void> {
    await this.port.open({ baudRate });
    this.baudRate = baudRate;
    this.isOpen = true;
    this.buf = '';
    this.raw = [];
    this.reading = this.readLoop();
  }

  // gives the port back closed, so esptool-js can open it at its own baud rate
  async close(): Promise<void> {
    if (!this.isOpen) return;
    this.isOpen = false;
    try {
      await this.reader?.cancel();
    } catch {
      // already gone, e.g. unplugged
    }
    await this.reading;
    try {
      await this.port.close();
    } catch {
      // as above
    }
  }

  private async readLoop(): Promise<void> {
    const readable = this.port.readable;
    if (!readable) return;
    this.reader = readable.getReader();
    try {
      for (;;) {
        const { value, done } = await this.reader.read();
        if (done) break;
        if (!value?.length) continue;
        const text = this.decoder.decode(value, { stream: true });
        this.buf += text;
        this.raw.push(...value);
        if (this.raw.length > 4096) this.raw.splice(0, this.raw.length - 4096);
        this.lastRxMs = performance.now();
        for (const l of this.listeners) l(text);
        for (const l of this.byteListeners) l(value);
      }
    } catch {
      // the port went away; isOpen tells the caller
    } finally {
      this.reader.releaseLock();
      this.reader = undefined;
      const lost = this.isOpen; // close() clears it first
      this.isOpen = false;
      if (lost) this.onLost?.();
    }
  }

  // the same bytes undecoded, as they arrive: the loopback test counts them
  onBytes(listener: (bytes: Uint8Array) => void): () => void {
    this.byteListeners.add(listener);
    return () => this.byteListeners.delete(listener);
  }

  onText(listener: (text: string) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  async write(text: string): Promise<void> {
    const writer = this.port.writable?.getWriter();
    if (!writer) throw new Error('port not writable');
    try {
      await writer.write(encoder.encode(text));
    } finally {
      writer.releaseLock();
    }
  }

  take(): string {
    const b = this.buf;
    this.buf = '';
    this.raw = [];
    return b;
  }

  bytes(): Uint8Array {
    return Uint8Array.from(this.raw);
  }

  async writeBytes(data: Uint8Array): Promise<void> {
    const writer = this.port.writable?.getWriter();
    if (!writer) throw new Error('port not writable');
    try {
      await writer.write(data);
    } finally {
      writer.releaseLock();
    }
  }

  // waits for the text to contain pattern; returns everything received so far, or undefined on timeout
  async waitFor(pattern: RegExp, timeoutMs: number): Promise<string | undefined> {
    const end = performance.now() + timeoutMs;
    while (performance.now() < end) {
      if (pattern.test(this.buf)) return this.take();
      await sleep(10);
    }
    return undefined;
  }

  // waits until nothing arrived for quietMs, at most maxMs; returns what came. The first of it may take firstMs
  async waitQuiet(quietMs: number, maxMs: number, firstMs = quietMs): Promise<string> {
    const start = performance.now();
    let quiet = false;
    for (;;) {
      const now = performance.now();
      const last = Math.max(this.lastRxMs, start);
      const wasQuiet = quiet;
      quiet = now - last >= (this.buf ? quietMs : Math.max(quietMs, firstMs));
      // seen twice: when the page itself stood still, what came meanwhile is read only now
      if ((quiet && wasQuiet) || now - start >= maxMs) return this.take();
      await sleep(10);
    }
  }
}

export const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms));
