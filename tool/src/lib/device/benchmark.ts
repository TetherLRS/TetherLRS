// The loopback test: with Rx Test = loopback the receiver sends back up what came down, so a known stream paced
// into the Tx's data port shows what the link carries: bytes per second each way, what went missing, the round trip.

import { DeviceLink, sleep } from './link';
import type { TxSession } from './tx';

export interface BenchmarkOptions {
  seconds: number;
  rateBps: number; // what the host feeds the Tx, bytes per second; FASTEST: as much as the link takes
}

export interface BenchmarkProgress {
  elapsedMs: number;
  sent: number;
  received: number; // of the stream: not what is out of sequence
  lost: number; // bytes the stream skipped, counted from the gaps in the sequence, and at the end what never came
  errors: number; // bytes out of sequence
  repeats: boolean; // the serial adapter gave the same USB packet again and again
  rttMs?: number; // the first byte, out and back
  nowBps?: number; // with FASTEST: what comes back just now
}

export interface BenchmarkResult extends BenchmarkProgress {
  sentBps: number;
  receivedBps: number;
}

export const FASTEST = 0;
export const RATES = [FASTEST, 500, 1000, 2000, 4000, 8000];
export const DURATIONS = [10, 30, 60];

// The stream: 16 bit words that count up, so a gap and a shift both show, but scrambled: the link compresses what it
// can, and the test is to show what it carries of anything
const scrambled = new Uint16Array(65536);
const counted = new Uint16Array(65536); // the way back
for (let n = 0; n < 65536; n++) {
  let w = Math.imul(n, 0x9e3b) & 0xffff; // times an odd number, and folded: every word comes once
  w ^= w >> 7;
  w = Math.imul(w, 0x6a35) & 0xffff;
  w ^= w >> 9;
  scrambled[n] = w;
  counted[w] = n;
}

export function words(from: number, count: number): Uint8Array {
  const b = new Uint8Array(count * 2);
  for (let i = 0; i < count; i++) {
    const w = scrambled[(from + i) & 0xffff];
    b[2 * i] = w & 0xff;
    b[2 * i + 1] = w >> 8;
  }
  return b;
}

// follows the words coming back: ok, a gap (lost), or a byte out of place (error, then one byte on to realign). Two
// words in a row make a gap: one alone may look like it by chance
export class WordChecker {
  sent = 0; // words: what comes back is one of them
  expected = 0; // words: all before it came back or were lost
  lost = 0;
  errors = 0;
  private pending: number[] = [];

  feed(bytes: Uint8Array): void {
    const old = this.sent - this.expected - 0x8000;
    if (old > 0) {
      this.lost += old * 2; // the radios hold 1024 words: these come no more, and their numbers come round again
      this.expected += old;
    }
    const p = this.pending;
    p.push(...bytes);
    let i = 0; // what is done with goes in one splice at the end: each splice moves the whole array
    while (p.length - i >= 2) {
      const w = counted[p[i] | (p[i + 1] << 8)];
      const ahead = (w - this.expected) & 0xffff;
      const onItsWay = ahead < this.sent - this.expected;
      if (onItsWay && ahead && p.length - i < 4) break; // the next one tells
      if (onItsWay && (!ahead || counted[p[i + 2] | (p[i + 3] << 8)] === ((w + 1) & 0xffff))) {
        this.lost += ahead * 2;
        this.expected += ahead + 1;
        i += 2;
      } else {
        this.errors++;
        i++;
      }
    }
    p.splice(0, i);
  }
}

// A hung FTDI adapter gives one 62 byte USB packet again and again and drops what came meanwhile; the stream never repeats
const PACKET = 62;

export class RepeatedPackets {
  seen = false;
  private last = new Uint8Array(PACKET);
  private at = 0;
  private same = 0; // bytes in a row that are what came one packet before

  feed(bytes: Uint8Array): void {
    for (const b of bytes) {
      this.same = b === this.last[this.at] ? this.same + 1 : 0;
      this.last[this.at] = b;
      this.at = (this.at + 1) % PACKET;
      if (this.same === 2 * PACKET) this.seen = true;
    }
  }
}

// How many bytes are on their way at a time when the test is to find what the link takes: twice as many as long as more
// comes back for it. The radios have room for 2048, so what is too much waits there and is not lost
export class Window {
  size = 256;
  bps = 0; // what came back lately
  private most = 1600;
  private best = 0;
  private lost = 0;
  private from = { ms: 0, received: 0 };

  update(ms: number, received: number, lost: number): void {
    if (lost > this.lost && this.size > 256) this.size = this.most = this.size / 2; // one with less room
    const fits = lost === this.lost;
    this.lost = lost;
    if (ms - this.from.ms < 400) return;
    this.bps = ((received - this.from.received) * 1000) / (ms - this.from.ms);
    if (fits && this.bps > this.best * 1.1) {
      this.best = this.bps;
      this.size = Math.min(this.most, this.size * 2);
    }
    this.from = { ms, received };
  }
}

const SETTLE_MS = 2500; // until then it finds that out, and its speed counts from there

// the Tx must be in its CLI when this starts, and is back in it when it returns; stop() asked every 50 ms
export async function runLoopback(
  link: DeviceLink,
  tx: TxSession,
  opts: BenchmarkOptions,
  onProgress: (p: BenchmarkProgress) => void,
  stop: () => boolean = () => false,
): Promise<BenchmarkResult> {
  const checker = new WordChecker();
  const repeated = new RepeatedPackets();
  const fastest = opts.rateBps === FASTEST;
  const window = new Window();
  let settled = { ms: 0, received: 0 };
  let rttMs: number | undefined;
  let firstSentAt = 0;
  await tx.exitCommandMode(); // its answer is not part of the count
  link.take();
  const stopListen = link.onBytes((b) => {
    if (rttMs === undefined && firstSentAt) rttMs = performance.now() - firstSentAt;
    const before = received();
    checker.feed(b);
    if (received() > before) {
      movedMs = performance.now();
      gaveUp = 0;
    }
    repeated.feed(b);
  });
  const sent = () => 2 * checker.sent;
  const received = () => 2 * checker.expected - checker.lost;
  const start = performance.now();
  let movedMs = start; // when the last of the stream came
  let gaveUp = 0; // bytes on their way that will not come any more
  let feedEnd = start;
  let fedBps = 0;
  let shownMs = -Infinity;
  const progress = (): BenchmarkProgress => ({
    elapsedMs: performance.now() - start, sent: sent(), received: received(), lost: checker.lost, errors: checker.errors, repeats: repeated.seen, rttMs,
    nowBps: fastest && window.bps ? Math.round(window.bps) : undefined,
  });
  const waiting = () => 2 * (checker.sent - checker.expected);
  try {
    while (performance.now() - start < opts.seconds * 1000 && !stop()) {
      const ms = performance.now() - start;
      if (fastest) window.update(ms, received(), checker.lost);
      if (fastest && !settled.ms && ms >= SETTLE_MS) settled = { ms, received: received() };
      if (performance.now() - movedMs > 1000) {
        movedMs = performance.now();
        gaveUp = waiting(); // or nothing more would be sent
      }
      const due = fastest ? window.size + gaveUp - waiting() : Math.floor((ms / 1000) * opts.rateBps) - sent(); // what is owed by now
      const count = Math.min(Math.max(0, Math.floor(due / 2)), 512);
      if (count) {
        if (!firstSentAt) firstSentAt = performance.now();
        const from = checker.sent;
        checker.sent += count; // before it goes: it may be back at once
        await link.writeBytes(words(from, count));
      }
      if (ms - shownMs >= 50) {
        shownMs = ms;
        onProgress(progress());
      }
      await sleep(fastest ? 10 : 50);
    }
    // the tail comes back within a second or two, or as long as it takes; the CLI's escape wants a quiet second anyway
    feedEnd = performance.now();
    fedBps = ((received() - settled.received) * 1000) / Math.max(1, feedEnd - start - settled.ms);
    while (performance.now() - feedEnd < 2000 || (waiting() > 0 && performance.now() - movedMs < 1000)) {
      await sleep(100);
      onProgress(progress());
    }
  } finally {
    stopListen();
    await tx.enterCommandMode();
  }
  const p = progress();
  p.lost = p.sent - p.received;
  const seconds = Math.max(0.001, (feedEnd - start) / 1000); // the feeding time: not the tail, not the way back into the CLI
  return { ...p, sentBps: Math.round(p.sent / seconds), receivedBps: Math.round(fastest ? fedBps : p.received / seconds) };
}
