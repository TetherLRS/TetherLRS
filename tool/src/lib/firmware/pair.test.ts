import { beforeEach, describe, expect, it, vi } from 'vitest';
import { app } from '../app.svelte';
import { DemoSerialPort } from '../serial/demo-port';
import type { PortEntry } from '../serial/ports';
import type { FirmwareInfo } from './manifest';
import { pair } from './pair.svelte';
import { radios } from './radios.svelte';

const NEW = 'v2.1';
const hex = (b: ArrayBuffer | Uint8Array) => Array.from(new Uint8Array(b), (x) => x.toString(16).padStart(2, '0')).join('');

async function build(env: string, role: 'Tx' | 'Rx', device: string): Promise<{ info: FirmwareInfo; image: Uint8Array }> {
  const image = Uint8Array.from({ length: 30000 }, (_, i) => (i * 31 + (i >> 8) * 7 + role.length) & 0xff);
  image.set(new TextEncoder().encode(`TetherLRS:${role}:${device}:${NEW}:`), 1000);
  const file = { size: image.length, sha256: hex(await crypto.subtle.digest('SHA-256', image as BufferSource)) };
  return { info: { env, version: NEW, role, device, chip: 'esp32s3', app_offset: 0x10000, 'firmware.bin': file, 'full.bin': file }, image };
}

let port: DemoSerialPort;
async function connect(receivers = 1) {
  port = new DemoSerialPort();
  const entry: PortEntry = { key: 'demo', nativeUsb: false, label: 'Demo Tx', kind: 'demo', name: '', via: '', detail: '', port: port as unknown as SerialPort };
  await app.connect(entry);
  if (receivers > 1) await app.setParam('Rx Count', receivers); // by its name
  for (const u of port['updates']) u.tmoMs = 900;
}

describe('the ground radio and its receivers in one go', () => {
  beforeEach(async () => {
    const all = [await build('tx-dake', 'Tx', 'DAKEFPV 900 MAX 1W'), await build('rx-dake', 'Rx', 'DAKEFPV 900 NANOPRO')];
    app.manifest = Object.fromEntries(all.map((x) => [x.info.env, x.info]));
    vi.stubGlobal('fetch', async (url: URL) => new Response(all.find((x) => String(url).endsWith(`/${x.info.env}.bin`))!.image as BodyInit));
    pair.clear();
  });

  it('both get it, the receiver first', async () => {
    await connect();
    expect(pair.rows.map((r) => [r.title, r.runs, r.info?.version, r.why])).toEqual([
      ['Receiver', 'v2.0-dev', NEW, undefined],
      ['Ground radio', 'v2.0-dev', NEW, undefined],
    ]);
    const run = pair.start();
    const order: string[] = [];
    const watch = setInterval(() => {
      const s = pair.rows.map((r) => r.state).join();
      if (order.at(-1) !== s) order.push(s);
    }, 5);
    await run;
    clearInterval(watch);
    expect([pair.error, pair.done]).toEqual(['', `Both run ${NEW} now, and are connected.`]);
    expect(order.filter((s) => s !== 'done,done' && s !== 'waits,waits' && s !== 'has it,waits')).toEqual(['sending,waits', 'starts,waits', 'done,waits', 'done,writing', 'starts,done']);
    expect(app.version).toMatchObject({ txVersion: NEW, rxVersion: NEW, rxConnected: true });
    await app.disconnect();
  }, 60000);

  it('several receivers: none restarts before all of them have it', async () => {
    await connect(3);
    expect(pair.rows.map((r) => r.title)).toEqual(['Receiver 0', 'Receiver 1', 'Receiver 2', 'Ground radio']);
    let early = false;
    const watch = setInterval(() => {
      const s = pair.rows.map((r) => r.state);
      if (s.slice(0, 3).includes('starts') && s.slice(0, 3).some((x) => x === 'waits' || x === 'sending')) early = true;
    }, 5);
    await pair.start();
    clearInterval(watch);
    expect([pair.error, pair.done]).toEqual(['', `All 4 run ${NEW} now, and are connected.`]);
    expect(early).toBe(false);
    expect(port['updates'].slice(0, 3).map((u) => u.version)).toEqual([NEW, NEW, NEW]);
    await app.disconnect();
  }, 90000);

  it('leaves the ground radio alone when the new one does not start on the receiver, or it is stopped', async () => {
    await connect();
    port.rxUpdate.goesBack = true;
    await pair.start();
    expect(pair.error).toMatch(/^Receiver: it is back with the firmware it had/);
    expect(port.txVersion).toBe('v2.0-dev');
    pair.clear();
    const run = pair.start();
    pair.stop();
    await run;
    expect(pair.error).toMatch(/^Stopped\. Nothing has changed/);
    expect(app.version).toMatchObject({ txVersion: 'v2.0-dev', rxVersion: 'v2.0-dev' });
    await app.disconnect();
  }, 60000);

  it('says who cannot', async () => {
    await connect();
    app.manifest!['rx-dake'].chip = 'esp8266';
    app.manifest!['tx-dake'].version = 'v3.0';
    expect(pair.rows.map((r) => r.why)).toEqual([expect.stringMatching(/no room/), expect.stringMatching(/does not take over its settings/)]);
    await pair.start();
    expect(pair.running).toBe(false);
    expect(port.txVersion).toBe('v2.0-dev');
    await app.disconnect();
  }, 20000);
});

describe('the ground radio over its cable', () => {
  it('gets the image that is there already: the network may be gone by now', async () => {
    const { info, image } = await build('tx-dake', 'Tx', 'DAKEFPV 900 MAX 1W');
    const fetched = vi.fn(async () => { throw new Error('no network'); });
    vi.stubGlobal('fetch', fetched);
    const written: Uint8Array[] = [];
    const entry: PortEntry = { key: 'usb', nativeUsb: true, label: 'Radio', kind: 'adapter', name: '', via: '', detail: '', port: {} as SerialPort };
    const radio = { entry, found: { family: 'TetherLRS', role: 'Tx', name: info.device, version: 'v2.0' } };
    radios['session'] = { update: async (data: Uint8Array) => (written.push(data), false), close: async () => true, retries: 0 } as never;
    radios.role = 'Tx';
    await radios['write'](radio as never, info, '', image);
    expect(written).toEqual([image]);
    expect(fetched).not.toHaveBeenCalled();
  });
});
