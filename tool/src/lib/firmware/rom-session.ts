// One esptool-js session per trip to the ROM bootloader: identifying, backing up and flashing all go through it, so
// no second handshake ever meets a stub that is already running (on a plain adapter only a power cycle undoes that).

import { ESPLoader, Transport, type IEspLoaderTerminal } from 'esptool-js';
import { copyCommand, EBOOT_COMMAND_AT, padToSector, readSlots, STAGE_AT, STAGE_SIZE, switchRecord, type Slots } from './boot-slots';
import { readLayout, whatRuns, type Running } from './detect';
import { SLIP_END } from './elrs';
import { md5 } from './md5';

export interface Progress {
  log: (line: string) => void;
  progress: (done: number, total: number) => void;
}

function terminal(log: (line: string) => void): IEspLoaderTerminal {
  let line = '';
  return {
    clean: () => {},
    write: (data: string) => {
      line += data;
    },
    writeLine: (data: string) => {
      log(line + data);
      line = '';
    },
  };
}

const sleep = (ms: number) => new Promise<undefined>((r) => setTimeout(() => r(undefined), ms));

// esptool-js gives up on a read at its timeout but leaves it pending, so the next bytes went to that orphan and the
// ROM's replies arrived without their start: one pending read, kept for the next call
function keepPendingRead(transport: Transport): void {
  const t = transport as unknown as {
    reader?: ReadableStreamDefaultReader<Uint8Array>;
    buffer: Uint8Array;
    readLoop: (timeout: number) => AsyncGenerator<Uint8Array>;
    flushInput: () => Promise<void>;
  };
  let pending: { reader: ReadableStreamDefaultReader<Uint8Array>; read: Promise<ReadableStreamReadResult<Uint8Array>> } | undefined;
  t.readLoop = async function* (timeout: number) {
    const reader = t.reader;
    if (!reader) return;
    try {
      while (true) {
        if (pending?.reader !== reader) pending = { reader, read: reader.read() };
        const r = await Promise.race([pending.read, sleep(timeout)]);
        if (!r) return;
        pending = undefined;
        if (r.done || !r.value) return;
        yield r.value;
      }
    } catch {
      // the port went away
    } finally {
      t.buffer = new Uint8Array(0);
    }
  };
  // the original waits on reader.closed, which never settles while the port is open
  t.flushInput = async () => {
    t.buffer = new Uint8Array(0);
  };
}

function binaryString(data: Uint8Array): string {
  let s = '';
  for (let i = 0; i < data.length; i += 0x8000) s += String.fromCharCode(...data.subarray(i, i + 0x8000));
  return s;
}

// esptool-js's own disconnect waits for the reader's lock, which nothing releases after its cancel: it never returned
async function disconnect(transport: Transport): Promise<void> {
  const t = transport as unknown as { reader?: ReadableStreamDefaultReader<Uint8Array> };
  const reader = t.reader;
  t.reader = undefined;
  if (reader) {
    await reader.cancel().catch(() => {});
    try {
      reader.releaseLock();
    } catch {
      // already released
    }
  }
  await transport.device.close().catch(() => {});
}

const le32 = (n: number) => new Uint8Array([n & 0xff, (n >> 8) & 0xff, (n >> 16) & 0xff, (n >>> 24) & 0xff]);
const bytesOf = (s: string) => Uint8Array.from(s, (c) => c.charCodeAt(0));
const PIECE = 0x2000; // a bad piece costs this much again
const BLOCK = 0x400; // the stub sends one and waits for its ack
const BLOCK_TMO_MS = 700; // 90 ms of it at 115200
const NATIVE_BAUD = 921600;

// Plain adapters and their wires lose and flip bytes (an FT232R with a DAKEFPV did, several times a megabyte), and a
// native USB port loses some when the computer is late to fetch them (a UR500: up to every second 16 KB). So every
// piece read is checked by the MD5 the stub sends after it, and a bad one is ended at its first short block and read
// again; a write is checked by MD5 and done again if it does not match.
export class RomSession {
  retries = 0; // pieces read again and writes done again, for the log

  private constructor(
    private transport: Transport,
    private loader: ESPLoader,
    readonly chip: string, // as esptool describes it, e.g. ESP8285H16
    readonly chipName: string, // its family: ESP8266, ESP32-C3, ESP32-S3
    readonly flashId: number,
    readonly flashSize: number,
    readonly nativeUsb: boolean,
  ) {}

  // a native USB port: esptool-js resets the chip into the ROM itself; otherwise it has to be there already
  static async open(port: SerialPort, nativeUsb: boolean, cb: Progress, romBaud = 115200): Promise<RomSession> {
    const transport = new Transport(port, false);
    // adapters stay at the ROM's rate all along: some cannot do more, and a stub left at another rate is lost
    const loader = new ESPLoader({ transport, baudrate: nativeUsb ? NATIVE_BAUD : romBaud, romBaudrate: romBaud, terminal: terminal(cb.log) });
    keepPendingRead(transport);
    // only the stub changes its rate: the bytes of a native USB port go through its UART too, at that rate, while the
    // port itself has none. esptool-js reopened the port for it, and its disconnect() never returned (see below)
    loader.changeBaud = async () => {
      const pkt = new Uint8Array(8);
      pkt.set(le32(NATIVE_BAUD));
      pkt.set(le32(romBaud), 4);
      await loader.command(loader.ESP_CHANGE_BAUDRATE, pkt);
    };
    // main() passes the baud rate as the number of attempts, so a chip that never answers kept it trying for hours
    loader.detectChip = async (mode) => {
      await loader.connect(mode, nativeUsb ? 7 : 4);
      loader.info(`Detecting chip type... ${loader.chip.CHIP_NAME}`);
    };
    try {
      const chip = await loader.main(nativeUsb ? 'default_reset' : 'no_reset');
      // a stub left running by an earlier session: esptool-js skips its upload but never says it talks to a stub, so
      // its soft reset sent the ROM's sequence and the ESP8266 never left the stub (Restart did nothing)
      if ((loader as unknown as { syncStubDetected: boolean }).syncStubDetected) loader.IS_STUB = true;
      const flashId = (await loader.readFlashId()) >>> 0;
      const capacity = (flashId >> 16) & 0xff; // JEDEC: log2 of the size in bytes
      const flashSize = capacity >= 0x12 && capacity <= 0x18 ? 1 << capacity : 0x100000;
      return new RomSession(transport, loader, chip, loader.chip.CHIP_NAME, flashId, flashSize, nativeUsb);
    } catch (e) {
      await disconnect(transport);
      throw e;
    }
  }

  private read = (at: number, size: number) => this.readChecked(at, size);
  private slots = async (): Promise<Slots | undefined> => (this.chipName === 'ESP8266' ? undefined : readSlots(this.read));

  async identify(cb: Progress): Promise<Running | undefined> {
    const s = await this.slots();
    return whatRuns(this.read, this.chipName, cb.progress, s?.apps[s.running].at);
  }

  // a new application over TetherLRS, the old one whole until the new one is (boot-slots.ts); at: where it goes when
  // the radio has no room for both. True: it finishes by itself after the restart
  async update(image: Uint8Array, at: number, cb: Progress): Promise<boolean> {
    if (this.chipName === 'ESP8266') {
      const staged = padToSector(image);
      const end = (await readLayout(this.read, this.chipName))?.end ?? 0;
      if (staged.length > STAGE_SIZE || end > STAGE_AT) {
        cb.log('no room for a second firmware on it: keep it powered until this is done');
        await this.write(image, at, cb);
        return false;
      }
      cb.log('writing it next to the one that runs');
      await this.write(staged, STAGE_AT, cb);
      const words = copyCommand(STAGE_AT, 0, staged.length);
      for (let i = 0; i < words.length; i++) await this.loader.writeReg(EBOOT_COMMAND_AT + 4 * i, words[i]);
      return true;
    }
    const s = await this.slots();
    if (!s || image.length > s.apps[1 - s.running].size) {
      cb.log('no room for a second firmware on it: keep it powered until this is done');
      await this.write(image, s?.apps[s.running].at ?? at, cb);
      return false;
    }
    cb.log(`slot ${s.running + 1} of 2 runs: writing the other, at 0x${s.apps[1 - s.running].at.toString(16)}`);
    await this.write(image, s.apps[1 - s.running].at, cb);
    const r = switchRecord(s);
    await this.write(r.data, r.at, { log: cb.log, progress: () => {} });
    return false;
  }

  backup(cb: Progress): Promise<Uint8Array> {
    return this.readChecked(0, this.flashSize, (done) => cb.progress(done, this.flashSize));
  }

  async write(image: Uint8Array, address: number, cb: Progress): Promise<void> {
    for (let attempt = 0; ; attempt++) {
      try {
        await this.loader.writeFlash({
          fileArray: [{ data: binaryString(image), address }],
          flashSize: 'keep',
          flashMode: 'keep',
          flashFreq: 'keep',
          eraseAll: false,
          compress: true,
          reportProgress: (_i, written, total) => cb.progress(written, total),
          calculateMD5Hash: (s: string) => md5(bytesOf(s)),
        });
        return;
      } catch (e) {
        if (attempt >= 2) throw e;
        this.retries++;
        cb.log(`it did not arrive clean (${e instanceof Error ? e.message : String(e)}), writing it again`);
        await this.recover();
      }
    }
  }

  private async readChecked(at: number, size: number, done?: (n: number) => void): Promise<Uint8Array> {
    const out = new Uint8Array(size);
    for (let o = 0; o < size; o += PIECE) {
      const len = Math.min(PIECE, size - o);
      for (let attempt = 0; ; attempt++) {
        try {
          out.set(await this.readPiece(at + o, len), o);
          break;
        } catch (e) {
          if (attempt >= 9) throw new Error(`0x${(at + o).toString(16)} never arrived clean: ${e instanceof Error ? e.message : String(e)}`);
          this.retries++;
          await this.endRead();
          if (attempt >= 2) await this.recover(len);
        }
      }
      done?.(o + len);
    }
    return out;
  }

  private async readPiece(at: number, len: number): Promise<Uint8Array> {
    const pkt = new Uint8Array(16);
    [at, len, BLOCK, BLOCK].forEach((n, i) => pkt.set(le32(n), 4 * i));
    await this.loader.checkCommand('read flash', this.loader.ESP_READ_FLASH, pkt, 0, BLOCK_TMO_MS);
    const next = async (): Promise<Uint8Array> => (await this.transport.read(BLOCK_TMO_MS).next()).value ?? new Uint8Array(0);
    const out = new Uint8Array(len);
    for (let got = 0; got < len; ) {
      const block = await next();
      if (block.length !== Math.min(BLOCK, len - got)) throw new Error('bytes lost on the way');
      out.set(block, got);
      got += block.length;
      await this.transport.write(le32(got));
    }
    const digest = Array.from(await next(), (b) => b.toString(16).padStart(2, '0')).join('');
    if (digest !== md5(out)) throw new Error('changed on the way');
    return out;
  }

  // an ack for more than it sent makes the stub leave a read at once; its MD5 of the piece comes, then nothing
  private async endRead(): Promise<void> {
    await this.transport.write(le32(0xffffffff));
    await this.drain(150, 3000);
  }

  // until nothing more arrives for quietMs
  private async drain(quietMs: number, limitMs = 10000): Promise<void> {
    const t = this.transport as unknown as { readLoop: (ms: number) => AsyncGenerator<Uint8Array>; buffer: Uint8Array };
    const end = performance.now() + limitMs;
    while (performance.now() < end && !(await t.readLoop(quietMs).next()).done);
    t.buffer = new Uint8Array(0);
  }

  // back in step after a bad packet: the rest of an interrupted read let through and acked (the stub waits for it and
  // hears nothing else until then), then SYNC until it answers
  private async recover(readLen = 0): Promise<void> {
    await this.drain(500, readLen / 11 + 3000);
    if (readLen) await this.transport.write(le32(readLen));
    await this.drain(500);
    for (let i = 0; i < 6; i++) {
      if (i % 2) await this.delimiter();
      try {
        await this.loader.sync();
        return;
      } catch {
        await this.drain(300);
      }
    }
    throw new Error('it stopped answering');
  }

  // for a stub that takes the frames out of step, see romAnswers()
  private async delimiter(): Promise<void> {
    const writer = this.transport.device.writable?.getWriter();
    await writer?.write(new Uint8Array([SLIP_END]));
    writer?.releaseLock();
  }

  // esptool-js's own hard reset only lets RTS go, so the chip stayed in its bootloader
  private async rtsReset(): Promise<void> {
    await this.transport.setDTR(false);
    await this.transport.setRTS(true);
    await sleep(150);
    await this.transport.setRTS(false);
    await sleep(150);
  }

  // a C3 or S3 on a plain adapter restarts by its RTC watchdog, as esptool's watchdog_reset; the forced download boot
  // TetherLRS's systemboot set is cleared first, or it would come back to the ROM (registers from ESP-IDF's
  // rtc_cntl_reg.h: OPTION1 0x600080F4 on the C3, 0x6000812C on the S3)
  private async watchdogReset(): Promise<void> {
    const s3 = this.chipName === 'ESP32-S3';
    const rtc = 0x60008000;
    await this.loader.writeReg(s3 ? 0x6000812c : 0x600080f4, 0, 0x1);
    await this.loader.writeReg(rtc + (s3 ? 0xb0 : 0xa8), 0x50d83aa1); // unlock
    await this.loader.writeReg(rtc + (s3 ? 0x9c : 0x94), 2000); // timeout
    await this.loader.writeReg(rtc + (s3 ? 0x98 : 0x90), (1 << 31) | (5 << 28) | (1 << 8) | 2).catch(() => {}); // it may reset before answering
  }

  // run: start the firmware. A native USB port resets the chip; an ESP8266 jumps to its application; a C3 or S3 on a
  // plain adapter by its watchdog; anything else needs a power cycle, the caller says so.
  async close(run: boolean): Promise<boolean> {
    let started = false;
    try {
      if (run && this.nativeUsb) {
        await this.rtsReset();
        started = true;
      } else if (run && this.chipName === 'ESP8266') {
        await this.loader.after('soft_reset');
        started = true;
      } else if (run && (this.chipName === 'ESP32-C3' || this.chipName === 'ESP32-S3')) {
        await this.watchdogReset();
        started = true;
      }
    } catch {
      started = false;
    } finally {
      await disconnect(this.transport);
    }
    return started;
  }
}
