import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';
import { FASTEST, RepeatedPackets, Window, WordChecker, runLoopback, words, type BenchmarkOptions } from './benchmark';

describe('the word stream of the loopback test', () => {
  it('has every 16 bit word once, and goes round', () => {
    const b = words(0, 65536);
    const seen = new Set<number>();
    for (let i = 0; i < b.length; i += 2) seen.add(b[i] | (b[i + 1] << 8));
    expect(seen.size).toBe(65536);
    expect(Array.from(words(65535, 2)).slice(2)).toEqual(Array.from(words(0, 1)));
  });

  it('looks like noise, so that the link cannot compress it', () => {
    const b = words(1000, 4096);
    const count = new Array(256).fill(0);
    for (const c of b) count[c]++;
    expect(Math.max(...count)).toBeLessThan(80); // 32 of each on average
  });

  it('follows a clean stream, a gap, a byte out of place', () => {
    const c = new WordChecker();
    c.sent = 125;
    c.feed(words(0, 100));
    expect([c.lost, c.errors, c.expected]).toEqual([0, 0, 100]);
    c.feed(words(110, 10)); // ten words skipped
    expect([c.lost, c.errors, c.expected]).toEqual([20, 0, 120]);
    c.feed(new Uint8Array([0x99])); // a stray byte, then the stream goes on
    c.feed(words(120, 5));
    expect([c.lost, c.errors, c.expected]).toEqual([20, 1, 125]);
  });

  it('finds its way after stray bytes anywhere', () => {
    const c = new WordChecker();
    let from = 0;
    for (let i = 1; i <= 500; i++) {
      c.sent += 20;
      c.feed(new Uint8Array(1 + (i % 3)).fill((i * 37) & 0xff));
      c.feed(words(from, 20));
      from += 20;
      expect(c.expected).toBe(from);
    }
    expect(c.lost).toBe(0);
  });
});

// what comes back 20 ms after it went, as the test's own link gives it back
const loopback = async (opts: BenchmarkOptions, back: (b: Uint8Array, at: number, give: (b: Uint8Array) => void) => void) => {
  let listener: (b: Uint8Array) => void = () => {};
  let at = 0;
  const link = {
    take: () => new Uint8Array(),
    onBytes: (f: (b: Uint8Array) => void) => ((listener = f), () => (listener = () => {})),
    writeBytes: async (b: Uint8Array) => {
      const from = at;
      at += b.length;
      setTimeout(() => back(b, from, (b) => listener(b)), 20);
    },
  };
  const tx = { exitCommandMode: async () => {}, enterCommandMode: async () => {} };
  return runLoopback(link as unknown as DeviceLink, tx as unknown as TxSession, opts, () => {});
};

describe('a serial adapter that gives a packet again', () => {
  it('is told by the same 62 bytes three times in a row', () => {
    const r = new RepeatedPackets();
    r.feed(words(0, 20000));
    const packet = words(20000, 31);
    r.feed(packet);
    r.feed(packet); // twice may be anything
    r.feed(words(20031, 500));
    expect(r.seen).toBe(false);
    for (let i = 0; i < 3; i++) r.feed(packet);
    expect(r.seen).toBe(true);
  });

  it('does not count as data that came back, nor as speed', async () => {
    const r = await loopback({ seconds: 1, rateBps: 8000 }, (b, at, give) => {
      if (at < 6000 && at + b.length >= 6000) {
        for (let i = 0; i < 58; i++) give(b.slice(0, 62));
        give(b.slice(124)); // the second packet came meanwhile
      } else give(b);
    });
    expect([r.repeats, r.lost, r.errors]).toEqual([true, 62, 57 * 62]);
    expect(r.receivedBps).toBeLessThanOrEqual(r.sentBps);
  }, 10000);

  it('may take its time over it: the test goes on after, as fast as before', async () => {
    let gone = 0;
    const r = await loopback({ seconds: 5, rateBps: FASTEST }, (b, at, give) => {
      if (at >= 20000 && at < 22000) gone += b.length; // all that was on its way
      else give(b);
    });
    expect(r.received).toBeGreaterThan(40000);
    expect(r.lost).toBe(gone);
  }, 15000);
});

describe('the loopback test on a bad link', () => {
  it('ends in time when the last of it is lost and something else keeps coming', async () => {
    let more: ReturnType<typeof setInterval> | undefined;
    const start = performance.now();
    const r = await loopback({ seconds: 1, rateBps: 4000 }, (b, at, give) => {
      if (at < 3000) give(b);
      else more ??= setInterval(() => give(new Uint8Array([0x55, 0x55, 0x55])), 50);
    });
    clearInterval(more);
    expect(performance.now() - start).toBeLessThan(4000);
    expect(r.received).toBeLessThan(3500);
  }, 15000);

  it('goes on after a gap of any length', async () => {
    for (const [seconds, end] of [[3, 14000], [32, 210000]]) { // the second: more words than have a number of their own
      let gone = 0;
      const r = await loopback({ seconds, rateBps: 8000 }, (b, at, give) => {
        if (at >= 2000 && at < end) return void (gone += b.length);
        if (at >= end && at < end + b.length) give(words(0, 31)); // an old packet again
        give(b);
      });
      expect([r.lost, r.errors]).toEqual([gone, 62]);
      expect(r.received).toBeGreaterThan(10000);
    }
  }, 15000);

  it('takes nothing else for its own data', async () => {
    let noise = 1;
    const r = await loopback({ seconds: 1, rateBps: 8000 }, (b, _, give) => give(b.map(() => (noise = Math.imul(noise, 0x41c64e6d) + 12345) >>> 16)));
    expect(r.received).toBe(0);
    expect(r.errors).toBeGreaterThan(7000);
  }, 10000);
});

describe('as fast as it goes', () => {
  // a link of so many bytes a second, with this long from one end to the other and back
  const run = (bps: number, delayMs: number, room = 2048) => {
    const w = new Window();
    let queued = 0, received = 0, sent = 0, lost = 0, most = 0;
    const air: number[] = [];
    const speeds: number[] = [];
    for (let ms = 0; ms < 10000; ms += 10) {
      w.update(ms, received, lost);
      const due = Math.max(0, w.size - (sent - received - lost));
      sent += due;
      lost += Math.max(0, queued + due - room);
      queued = Math.min(room, queued + due);
      most = Math.max(most, queued);
      const n = Math.min(queued, bps / 100);
      queued -= n;
      air.push(n);
      if (air.length > delayMs / 10) received += air.shift()!;
      if (ms > 2500) speeds.push(w.bps);
    }
    return { speed: speeds.reduce((a, b) => a + b) / speeds.length, lost, most };
  };

  it('finds what a slow link and a fast one take, and loses nothing', () => {
    for (const [bps, delayMs] of [[700, 200], [1500, 100], [4100, 50], [11000, 40], [20000, 40], [30000, 40]]) {
      const r = run(bps, delayMs);
      expect(r.speed / bps).toBeGreaterThan(0.95);
      expect(r.lost).toBe(0);
    }
  });

  it('keeps few bytes waiting on a slow link', () => {
    expect(run(700, 200).most).toBeLessThan(1100);
  });

  it('sends less where the radio has less room', () => {
    expect(run(4100, 100, 400).lost).toBeLessThan(2000);
  });
});

describe('the loopback test on the demo Tx', () => {
  it('gets its bytes back from the demo receiver in loopback and lands in the CLI again', async () => {
    const port = new DemoSerialPort();
    const link = new DeviceLink(port as unknown as SerialPort);
    await link.open(57600);
    const tx = new TxSession(link);
    await tx.enterCommandMode();
    expect((await tx.setParam('Rx Test', 1)).ok).toBe(true);
    const seen: number[] = [];
    const r = await runLoopback(link, tx, { seconds: 1, rateBps: 2000 }, (p) => seen.push(p.received));
    expect(r.sent).toBeGreaterThan(1500);
    expect(r.received).toBe(r.sent);
    expect(r.lost + r.errors).toBe(0);
    expect(r.rttMs).toBeGreaterThan(0);
    expect(seen.length).toBeGreaterThan(10);
    expect((await tx.version())?.txName).toBe('DAKEFPV 900 MAX 1W TX'); // the CLI is back

    const f = await runLoopback(link, tx, { seconds: 4, rateBps: FASTEST }, () => {});
    expect(f.received).toBe(f.sent);
    expect(f.lost + f.errors).toBe(0);
    expect(f.receivedBps).toBeGreaterThan(3600); // the demo link takes 4100
    expect(f.receivedBps).toBeLessThan(4400);
    await link.close();
  }, 25000);
});
