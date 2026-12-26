import { afterEach, describe, expect, it, vi } from 'vitest';
import { app } from './app.svelte';
import { DemoSerialPort } from './serial/demo-port';
import type { PortEntry } from './serial/ports';
import { version as TOOL_VERSION } from '../../package.json';

const entry = (): PortEntry => ({ key: 'demo', nativeUsb: false, label: 'Demo Tx', kind: 'demo', name: '', via: '', detail: '', port: new DemoSerialPort() as unknown as SerialPort });
const until = async (ok: () => boolean, ms = 8000) => {
  for (const end = performance.now() + ms; !ok() && performance.now() < end; ) await new Promise((r) => setTimeout(r, 10));
  expect(ok()).toBe(true);
};

describe('versions', () => {
  afterEach(() => vi.unstubAllGlobals());
  const site = (root: string, rc?: string) =>
    vi.stubGlobal('fetch', async (url: URL) => {
      const v = String(url).includes('/rc/') ? rc : root;
      return v ? new Response(JSON.stringify({ x: { version: v } })) : new Response('', { status: 404 });
    });

  it('tells of a release that came out after this app', async () => {
    app.newRelease = '';
    site('v1.0.3', `v${TOOL_VERSION}`);
    await app.checkForUpdate();
    expect(app.newRelease).toBe('');
    site('v99.0'); // the candidates' list goes away with the release
    await app.checkForUpdate();
    expect(app.newRelease).toBe('v99.0');
    app.newRelease = '';
    site('');
    await app.checkForUpdate();
    expect(app.newRelease).toBe('');
  });

  it('knows a radio of a later major version', async () => {
    const e = entry();
    (e.port as unknown as DemoSerialPort).txVersion = 'v99.0';
    await app.connect(e);
    expect([app.newerRadio, app.locked]).toEqual(['v99.0', true]);
    await app.disconnect();
    await app.connect(entry());
    expect([app.newerRadio, app.locked]).toEqual(['', false]);
    await app.disconnect();
  }, 20000);
});

describe('one conversation at a time', () => {
  it('starts a stream asked for while the parameters are read only afterwards', async () => {
    const connecting = app.connect(entry());
    await until(() => app.connected); // the pages can be opened from here on
    void app.startStats();
    await connecting;
    expect(app.params.length).toBeGreaterThan(20);
    await until(() => app.stats.length > 0);
    await app.stopStats();
    expect(await app.setParam('Rx Test', 1)).toBe(true);
    expect(await app.setParam('Rx Test', 0)).toBe(true);
    await app.disconnect();
  }, 20000);

  it('has a stream again after Disconnect and Connect', async () => {
    const page = setInterval(() => app.state === 'connected' && !app.streaming && void app.startStats(), 10); // as the Device page
    await app.connect(entry());
    await until(() => app.stats.length > 0);
    for (const ms of [0, 100, 300, 700, 1500]) {
      const leaving = app.disconnect();
      await wait(ms);
      void app.startStats(); // another page opened meanwhile
      await leaving;
      expect(app.streaming).toBe(false);
      await app.connect(entry());
      await until(() => app.stats.length > 0);
    }
    clearInterval(page);
    await app.disconnect();
  }, 20000);

  it('has no stream on a page that shows none, also when a test ends there', async () => {
    await app.connect(entry());
    app.page = 'test';
    await app.startStats();
    const test = app.startBenchmark({ seconds: 1, rateBps: 1000 });
    await until(() => app.bench.running);
    app.page = 'params';
    await test;
    expect([app.bench.result?.lost, app.streaming, app.locked]).toEqual([0, false, false]);
    app.page = 'device';
    await app.disconnect();
  }, 20000);

  it('shows the receiver just picked where no stream runs', async () => {
    await app.connect(entry());
    await app.setParam('Rx Count', 3);
    await app.startStats();
    await until(() => app.receivers[0]?.selected && app.stats.some((s) => s?.mp));
    await app.stopStats();
    expect(await app.selectRx(1)).toBe(true);
    expect(app.receivers.map((r) => r.selected)).toEqual([false, true, false]);
    await app.disconnect();
  }, 20000);

  it('gives the other connected receivers the settings of the one shown', async () => {
    await app.connect(entry());
    await app.setParam('Rx Count', 3);
    await app.setParam('Rx Ser Baudrate', 2);
    await app.setParam('Rx Ser Link Mode', 1);
    await app.setParam('Rx Mav System ID', 1);
    await app.applyToReceivers();
    expect(app.rxCopy.done).toEqual([{ slot: 1, silent: undefined, kept: [] }, { slot: 2, silent: undefined, kept: [] }]); // the fourth does not count
    const text = (name: string) => app.params.find((p) => p.name === name)?.text;
    expect(app.receivers.find((r) => r.selected)?.slot).toBe(0);
    expect(await app.selectRx(1)).toBe(true);
    expect(['Rx Ser Baudrate', 'Rx Ser Link Mode', 'Rx Mav System ID', 'Rx Slot'].map(text)).toEqual(['230400', 'mavlink', '51', '1']);
    expect(app.rxCopy.done).toBeUndefined();
    await app.disconnect();
  }, 30000);
});

// the port goes away, as when the cable is pulled
const unplug = (e: PortEntry) => (e.port as unknown as { out: ReadableStreamDefaultController }).out.error(new Error('gone'));
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

describe('a ground radio that is unplugged in the middle', () => {
  afterEach(() => app.disconnect());
  const jobs: [string, () => Promise<unknown>, number][] = [
    ['a setting', () => app.setParam('Rx Test', 1), 20],
    ['a save', () => app.save(), 300],
    ['the loopback', () => app.startBenchmark({ rateBps: 500, seconds: 5 }), 800],
    ['the channel scan', () => app.startScan(), 500],
    ['the list of sessions', () => app.loadHistory(), 20],
  ];
  for (const [name, job, ms] of jobs) {
    it(`leaves nothing running: ${name}`, async () => {
      const e = entry();
      await app.connect(e);
      const running = job();
      await wait(ms);
      expect(app.state).toBe('busy');
      unplug(e);
      await running;
      expect(app.state).toBe('idle'); // the Device page can connect again
      expect(app.error).toBe('Demo Tx was unplugged.');
      expect([app.bench.running, app.scan.running, app.unsaved, app.params.length]).toEqual([false, false, false, 0]);
      if (name === 'the loopback') expect(app.bench.error).toContain('Restart the receiver'); // it still sends everything back
    }, 20000);
  }

  it('a session that does not come can be asked for again', async () => {
    await app.connect(entry());
    await app.loadHistory();
    const number = app.history.list[0].number;
    const tx = app['tx']!;
    vi.spyOn(tx, 'session').mockRejectedValueOnce(new Error('the port failed'));
    await app.loadSession(number);
    expect([app.history.loading, app.history.failed]).toEqual([undefined, number]);
    await app.loadSession(number);
    expect(app.history.records[number]).toBeDefined();
  }, 20000);
});

describe('a save', () => {
  afterEach(() => app.disconnect());
  it('waits for a ground radio that restarts late', async () => {
    await app.connect(entry());
    const asked: (boolean | undefined)[] = [];
    const tx = app['tx']!;
    vi.spyOn(tx, 'enterCommandMode').mockImplementation(async (already) => {
      asked.push(already);
      tx.echoed = asked.length < 5; // still storing
      return !tx.echoed;
    });
    await app.save();
    expect(asked).toEqual([false, false, false, false, false]);
    expect([app.error, app.state]).toEqual(['', 'connected']);
  }, 20000);
  it('gives up soon on one that says nothing', async () => {
    await app.connect(entry());
    const enter = vi.spyOn(app['tx']!, 'enterCommandMode').mockResolvedValue(false);
    await app.save();
    expect(enter).toHaveBeenCalledTimes(3);
    expect(app.error).toMatch(/did not answer after its restart/);
  }, 20000);
});
