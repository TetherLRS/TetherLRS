// A new firmware for the receiver over the radio link: the ground radio's CLI command update rx passes these frames on
// to the receiver and brings its answers back, firmware/src/common/update_frames.h. Each answer tells the byte the
// receiver waits for: what gets lost goes again, and a transfer goes on where it was.

import { x25 } from '../firmware/mavlink';
import { sleep, type DeviceLink } from './link';

const START = 0x55; // 'U'
const ASK = 0;
const BEGIN = 1;
const DATA = 2;
const END = 3;
const GO = 4;

const NOT_HERE = 0;
export const READY = 1;
export const WRITING = 2;
export const CHECKED = 3;
export const DONE = 4;
export const FAILED = 5;

const STATUS_LEN = 18;
const PIECE = 240;
const WINDOW = 960; // on the way at once: more fills what the ground radio can hold
const ELF_SHA = 0xb0; // in an ESP32 application image, the first bytes tell one firmware from another

const ERRORS = [
  '',
  'the new firmware does not fit into it',
  'its flash does not take the new firmware',
  'this firmware is for another board, or of another major version',
  'the new firmware arrived damaged',
];

export interface RxStatus {
  state: number;
  error: number;
  id: number; // of the transfer it is about
  next: number;
  running: string;
}

export type RxUpdateStep = 'asking' | 'preparing' | 'sending' | 'checking' | 'restarting';
export type RxUpdateProgress = (step: RxUpdateStep, sent: number, total: number) => void;

export interface RxUpdateResult {
  ok: boolean;
  message?: string; // why not; or 'already', 'checked' (hold), 'away' (waitMs is over)
}

export interface RxUpdateOptions {
  look?: boolean; // only whether it runs this image
  hold?: boolean; // the receiver has it, whole, and starts it when this is called again without
  waitMs?: number; // how long it may take to come back: 'away' is good then, the ground radio may have to change first
}

// seconds left, from how the sending went so far
export function pace(): (step: RxUpdateStep, sent: number, total: number) => number | undefined {
  let from: { ms: number; sent: number } | undefined;
  return (step, sent, total) => {
    const now = performance.now();
    if (step !== 'sending') from = undefined;
    else from ??= { ms: now, sent };
    const ran = from ? now - from.ms : 0;
    return from && ran > 3000 && sent > from.sent ? Math.ceil(((total - sent) * ran) / (sent - from.sent) / 1000) : undefined;
  };
}

const hex = (b: Uint8Array) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');

export function updateFrame(what: number, value: number, data: Uint8Array = new Uint8Array()): Uint8Array {
  const f = new Uint8Array(7 + data.length + 2);
  const v = new DataView(f.buffer);
  f[0] = START;
  f[1] = what;
  f[2] = data.length;
  v.setUint32(3, value, true);
  f.set(data, 7);
  v.setUint16(7 + data.length, x25(f.subarray(0, 7 + data.length)), true);
  return f;
}

// the answers in what came, and the bytes left over: the CLI's text is between them
export function parseStatuses(buf: Uint8Array): { statuses: RxStatus[]; rest: Uint8Array } {
  const statuses: RxStatus[] = [];
  let i = 0;
  while (buf.length - i >= STATUS_LEN) {
    const s = buf.subarray(i, i + STATUS_LEN);
    const v = new DataView(s.buffer, s.byteOffset, STATUS_LEN);
    if (s[0] !== START || v.getUint16(16, true) !== x25(s.subarray(0, 16))) {
      i++;
      continue;
    }
    statuses.push({ state: s[1], error: s[2], id: s[3], next: v.getUint32(4, true), running: hex(s.subarray(8, 16)) });
    i += STATUS_LEN;
  }
  return { statuses, rest: buf.slice(i) };
}

// the other way round, for the demo's receiver
export function parseFrames(buf: Uint8Array): { frames: { what: number; value: number; data: Uint8Array }[]; rest: Uint8Array } {
  const frames: { what: number; value: number; data: Uint8Array }[] = [];
  let i = 0;
  while (buf.length - i >= 9) {
    const n = buf[i + 2];
    if (buf[i] !== START || buf[i + 1] > GO || n > PIECE) {
      i++;
      continue;
    }
    if (buf.length - i < 9 + n) break;
    const v = new DataView(buf.buffer, buf.byteOffset + i, 9 + n);
    if (v.getUint16(7 + n, true) !== x25(buf.subarray(i, i + 7 + n))) {
      i++;
      continue;
    }
    frames.push({ what: buf[i + 1], value: v.getUint32(3, true), data: buf.slice(i + 7, i + 7 + n) });
    i += 9 + n;
  }
  return { frames, rest: buf.slice(i) };
}

export function statusFrame(s: RxStatus): Uint8Array {
  const b = new Uint8Array(STATUS_LEN);
  const v = new DataView(b.buffer);
  b.set([START, s.state, s.error, s.id]);
  v.setUint32(4, s.next, true);
  b.set(s.running.match(/../g)!.map((h) => parseInt(h, 16)), 8);
  v.setUint16(16, x25(b.subarray(0, 16)), true);
  return b;
}

// in the ground radio's command mode, the receiver linked; the command line is back when it returns
export async function updateReceiver(link: DeviceLink, image: Uint8Array, progress: RxUpdateProgress, stop: () => boolean, opts: RxUpdateOptions = {}): Promise<RxUpdateResult> {
  const ours = hex(image.subarray(ELF_SHA, ELF_SHA + 8));
  const id = image[image.length - 1];
  let rest: Uint8Array = new Uint8Array();
  let st: RxStatus | undefined; // the newest, about this transfer once it has begun
  let begun = false;
  let heard = 0;
  const off = link.onBytes((bytes) => {
    const buf = new Uint8Array(rest.length + bytes.length);
    buf.set(rest);
    buf.set(bytes, rest.length);
    const got = parseStatuses(buf);
    rest = got.rest;
    // one that restarted knows of no transfer
    for (const s of got.statuses) if (!begun || s.id === id || s.state === READY) st = s;
    if (got.statuses.length) heard = performance.now();
  });

  const now = () => performance.now();
  let spoke = 0;
  const say = async (what: number, value = 0, data?: Uint8Array) => {
    spoke = now();
    await link.writeBytes(updateFrame(what, value, data));
  };
  const ask = async (everyMs: number) => {
    if (now() - spoke >= everyMs) await say(ASK);
  };
  const no = (message: string): RxUpdateResult => ({ ok: false, message });
  const gone = () => !link.isOpen || stop();
  const left = (what = 'stopped') => no(link.isOpen ? what : 'the ground radio was unplugged');

  const run = async (): Promise<RxUpdateResult> => {
    progress('asking', 0, image.length);
    link.take();
    await link.write('update rx\r');
    const answer = (await link.waitFor(/sends the receiver a firmware|invalid cmd|err: .*[\r\n]/, 2000)) ?? '';
    if (/invalid cmd/.test(answer)) return no('the ground radio has no such command yet: update the ground radio first');
    const err = /err: (.*?)\r?\n/.exec(answer);
    if (err) return no(err[1]);
    if (!answer) return no('the ground radio does not answer');

    // what it runs; a failure it told of already is over with the next question
    let end = now() + 6000;
    while (!st || st.state === FAILED || st.state === DONE) {
      if (gone()) return left();
      if (now() > end) return no(st ? 'the receiver is not ready, try again' : "the receiver does not know of updates over the link: this one by cable, or its autopilot's passthrough");
      await ask(300);
      await sleep(20);
    }
    if (st.state === NOT_HERE) return no('this receiver has no room for a second firmware: update it by cable');
    const before = st.running;
    if (opts.look) return { ok: before === ours, message: before === ours ? 'already' : 'it runs another firmware' };

    // the receiver erases first: the link stops for that, and comes back
    const begin = async () => {
      progress('preparing', 0, image.length);
      for (let i = 0; i < 3; i++) {
        begun = true;
        st = undefined;
        await say(BEGIN, image.length, image.subarray(image.length - 8));
        end = now() + 8000;
        while (now() < end && !gone()) {
          const s = st as RxStatus | undefined;
          if (s && s.state !== READY) return s;
          await ask(300);
          await sleep(20);
        }
        if (gone()) break;
      }
      return undefined;
    };
    if (before === ours && st.state === READY) return { ok: true, message: 'already' };
    let s = await begin();
    if (!s) return gone() ? left() : no('the receiver did not get ready: is the link good?');

    let sent = s.next;
    let last = s.next;
    let moved = now(); // when it last got further
    let again = now(); // or was sent again
    let ended = false;
    let went = false;
    while (s.state === WRITING || s.state === READY || s.state === CHECKED) {
      if (gone()) return left('stopped, the receiver keeps the firmware it runs. The next time it goes on from there');
      if (st) s = st;
      if (s.state === CHECKED) {
        if (opts.hold) return { ok: true, message: 'checked' };
        if (!went || now() - spoke > 1000) await say(GO);
        went = true;
        if (now() - heard > 8000) break; // its last answer got lost: it restarts without
        await sleep(20);
        continue;
      }
      if (s.state === READY) {
        if (s.running === ours) return { ok: true };
        s = await begin(); // it lost its power on the way
        if (!s) return no('the receiver restarted, and did not get ready again');
        sent = last = s.next;
        moved = again = now();
        ended = false;
        continue;
      }
      if (s.next !== last) {
        last = s.next;
        moved = again = now();
        sent = Math.max(sent, last);
        progress('sending', last, image.length);
      }
      if (now() - moved > 20000) return no('nothing gets through any more: with a better link it goes on where it was');
      if (last === image.length) {
        if (!ended || now() - spoke > 1500) {
          ended = true;
          progress('checking', last, image.length);
          await say(END, image.length);
        }
      } else {
        if (now() - again > 500) {
          sent = last;
          again = now();
        }
        while (sent < image.length && sent - last < WINDOW) {
          const piece = image.subarray(sent, sent + PIECE);
          await say(DATA, sent, piece);
          sent += piece.length;
        }
      }
      await ask(300);
      await sleep(5);
    }
    if (s.state === FAILED) return no(ERRORS[s.error] || 'the receiver did not take the new firmware');

    // it restarts; without a link the new one gives way to the one before after a minute
    progress('restarting', image.length, image.length);
    end = now() + (opts.waitMs ?? 130000);
    while (now() < end) {
      if (gone()) return left('stopped while the receiver restarts, Connect shows what it runs');
      if (st?.state === READY) {
        if (st.running === ours) return { ok: true };
        return no('the new firmware did not find the ground radio, and the receiver went back by itself to the one before');
      }
      await ask(500);
      await sleep(50);
    }
    if (opts.waitMs !== undefined) return { ok: true, message: 'away' };
    return no('the receiver has not come back. Leave it powered: it tries the new firmware and the one before in turn, a minute each, until it finds the ground radio');
  };

  try {
    return await run();
  } finally {
    off();
    if (link.isOpen) await link.waitFor(/nothing came for|invalid cmd|err: /, 5000); // the ground radio's CLI ends it by itself
    link.take();
  }
}
