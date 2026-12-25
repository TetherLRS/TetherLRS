import { describe, expect, it } from 'vitest';
import { DeviceLink } from './link';
import { TxSession } from './tx';

// a port whose stream the test ends, as the desktop bridge does when the adapter is pulled out
function fakePort() {
  let ctrl!: ReadableStreamDefaultController<Uint8Array>;
  const port = {
    readable: null as ReadableStream<Uint8Array> | null,
    writable: new WritableStream<Uint8Array>(),
    async open() {
      port.readable = new ReadableStream<Uint8Array>({ start: (c) => void (ctrl = c) });
    },
    async close() {},
  };
  return { port: port as unknown as SerialPort, unplug: () => ctrl.close(), says: (text: string) => ctrl.enqueue(new TextEncoder().encode(text)) };
}

const tick = () => new Promise((r) => setTimeout(r, 10));

describe('a link whose port goes away', () => {
  it('says so when the stream ends by itself', async () => {
    const { port, unplug } = fakePort();
    const link = new DeviceLink(port);
    let lost = 0;
    link.onLost = () => lost++;
    await link.open(115200);
    unplug();
    await tick();
    expect(lost).toBe(1);
    expect(link.isOpen).toBe(false);
  });

  it('not when it is closed on purpose', async () => {
    const { port } = fakePort();
    const link = new DeviceLink(port);
    let lost = 0;
    link.onLost = () => lost++;
    await link.open(115200);
    await link.close();
    await tick();
    expect(lost).toBe(0);
  });
});

describe('what a command answers', () => {
  async function asked(at: [number, string][], quietMs = 250, maxMs = 3000) {
    const { port, says } = fakePort();
    const link = new DeviceLink(port);
    await link.open(115200);
    for (const [ms, text] of at) setTimeout(() => says(text), ms);
    const start = performance.now();
    const answer = await new TxSession(link).command('v', quietMs, maxMs);
    return { answer, ms: performance.now() - start };
  }

  it('is all of it, also when the first of it takes long', async () => {
    expect((await asked([[900, 'one\n'], [1100, 'two\n']])).answer).toBe('one\ntwo\n');
  });

  it('ends soon after the last of it', async () => {
    const { answer, ms } = await asked([[20, 'one\n'], [220, 'two\n'], [900, 'not its own\n']]);
    expect(answer).toBe('one\ntwo\n');
    expect(ms).toBeLessThan(500);
  });

  it('is nothing after a second without any', async () => {
    const { answer, ms } = await asked([]);
    expect(answer).toBe('');
    expect(ms).toBeLessThan(1100);
  });

  it('ends where it has to when it never stops', async () => {
    const { ms } = await asked(Array.from({ length: 100 }, (_, i) => [i * 100, 'x'] as [number, string]));
    expect(ms).toBeGreaterThan(2990);
    expect(ms).toBeLessThan(3100);
  });
});
