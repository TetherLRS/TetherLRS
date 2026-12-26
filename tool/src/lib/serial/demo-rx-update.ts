// The demo's receiver taking a new firmware over the link, as src/rx/rx_update.h does: slower things happen as they do
// there, the erase before it and the restart after it, the transfer itself goes faster than on the air.

import { CHECKED, DONE, FAILED, parseFrames, READY, statusFrame, WRITING } from '../device/rx-update';

const ERASE_MS = 1500;
const RESTART_MS = 2500;
const BYTES_PER_MS = 60;

export class DemoRxUpdate {
  running = 'd0d1d2d3d4d5d6d7';
  version = 'v2.0-RC1';
  goesBack = false; // the new firmware finds no ground radio
  tmoMs = 3000; // of the ground radio's command, without a byte from the app
  private rest: Uint8Array = new Uint8Array();
  private image: Uint8Array = new Uint8Array();
  private state = READY;
  private error = 0;
  private id = 0;
  private next = 0;
  private free = 0; // when the link has room for more
  private deafUntil = 0;
  private tmo?: ReturnType<typeof setTimeout>;
  private active = false;
  private gets?: string;

  constructor(
    private readonly send: (b: Uint8Array) => void,
    private readonly over: () => void,
  ) {}

  start(): void {
    this.active = true;
    this.rest = new Uint8Array();
    this.wait();
  }

  stop(): void {
    this.active = false;
    clearTimeout(this.tmo);
  }

  get on(): boolean {
    return this.active;
  }

  get up(): boolean {
    return performance.now() >= this.deafUntil;
  }

  private wait(): void {
    clearTimeout(this.tmo);
    this.tmo = setTimeout(() => {
      this.active = false;
      this.over();
    }, this.tmoMs);
  }

  fromHost(bytes: Uint8Array): void {
    this.wait();
    const now = performance.now();
    this.free = Math.max(this.free, now) + bytes.length / BYTES_PER_MS;
    const { frames, rest } = parseFrames(new Uint8Array([...this.rest, ...bytes]));
    this.rest = rest;
    setTimeout(() => {
      if (this.active && this.up) for (const f of frames) this.take(f.what, f.value, f.data);
    }, this.free - now);
  }

  private take(what: number, value: number, data: Uint8Array): void {
    if (what === 0 && this.state === FAILED) this.state = READY;
    if (what === 1 && !((this.state === WRITING || this.state === CHECKED) && this.id === data[7] && this.image.length === value)) {
      this.image = new Uint8Array(value);
      this.id = data[7];
      this.next = 0;
      this.state = WRITING;
      this.deafUntil = performance.now() + ERASE_MS;
      setTimeout(() => this.tell(), ERASE_MS);
      return;
    }
    if (what === 2 && this.state === WRITING && value === this.next) {
      this.image.set(data, value);
      this.next += data.length;
    }
    if (what === 3 && this.state === WRITING && this.next === this.image.length) this.end();
    if (what === 4 && this.state === CHECKED) this.go();
    this.tell();
  }

  private end(): void {
    this.gets = /TetherLRS:Rx:[^:]+:(v[\w.-]+)/.exec(new TextDecoder('latin1').decode(this.image))?.[1];
    this.error = this.gets ? 0 : 3;
    this.state = this.gets ? CHECKED : FAILED;
  }

  private go(): void {
    this.state = DONE;
    const hex = Array.from(this.image.subarray(0xb0, 0xb8), (x) => x.toString(16).padStart(2, '0')).join('');
    this.deafUntil = performance.now() + 500 + RESTART_MS;
    setTimeout(() => {
      if (!this.goesBack) {
        this.running = hex;
        this.version = this.gets ?? this.version;
      }
      this.state = READY;
      this.id = this.next = 0;
    }, 500);
  }

  private tell(): void {
    if (this.active) this.send(statusFrame({ state: this.state, error: this.error, id: this.id, next: this.next, running: this.running }));
  }
}
