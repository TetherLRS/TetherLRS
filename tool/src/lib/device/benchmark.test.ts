import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';
import { FASTEST, Window, WordChecker, runLoopback, words } from './benchmark';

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
      c.feed(new Uint8Array(1 + (i % 3)).fill((i * 37) & 0xff));
      c.feed(words(from, 20));
      from += 20;
      expect(c.expected).toBe(from);
    }
    expect(c.lost).toBe(0);
  });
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
