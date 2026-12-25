import { describe, expect, it } from 'vitest';
import { app } from './app.svelte';
import { DemoSerialPort } from './serial/demo-port';
import type { PortEntry } from './serial/ports';

const entry = (): PortEntry => ({ key: 'demo', nativeUsb: false, label: 'Demo Tx', kind: 'demo', name: '', via: '', detail: '', port: new DemoSerialPort() as unknown as SerialPort });
const until = async (ok: () => boolean, ms = 8000) => {
  for (const end = performance.now() + ms; !ok() && performance.now() < end; ) await new Promise((r) => setTimeout(r, 10));
  expect(ok()).toBe(true);
};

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
