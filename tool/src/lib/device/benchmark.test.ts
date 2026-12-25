import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';
import { WordChecker, runLoopback, words } from './benchmark';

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
    await link.close();
  }, 15000);
});
