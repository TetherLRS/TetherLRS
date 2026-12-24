import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { parseFrames, parseStatuses, statusFrame, updateFrame, updateReceiver, WRITING, type RxStatus, type RxUpdateStep } from './rx-update';
import { TxSession } from './tx';

const image = (size: number, seed: number, marker = 'TetherLRS:Rx:DAKEFPV 900 NANOPRO:v2.0:') => {
  const b = Uint8Array.from({ length: size }, (_, i) => (i * 31 + seed * (i >> 8) + seed) & 0xff);
  b.set(new TextEncoder().encode(marker), 1000);
  return b;
};
const hex = (b: Uint8Array) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');

async function session() {
  const port = new DemoSerialPort();
  port.rxUpdate.tmoMs = 900;
  const link = new DeviceLink(port as unknown as SerialPort);
  await link.open(57600);
  const tx = new TxSession(link);
  await tx.enterCommandMode();
  return { port, link, tx };
}

const never = () => false;

describe('a new firmware for the receiver over the link', () => {
  it('has the frames of the firmware', () => {
    // as firmware/src/common/update_frames.h packs them, taken from a ground radio's port
    expect(hex(updateFrame(0, 0))).toBe('55000000000000' + hex(updateFrame(0, 0).subarray(7)));
    const s: RxStatus = { state: WRITING, error: 0, id: 0x94, next: 0x010560, running: '974197bc929e5ab1' };
    expect(hex(statusFrame(s)).slice(0, 32)).toBe('5502009460050100974197bc929e5ab1');
    expect(parseStatuses(Uint8Array.from('5502009460050100974197bc929e5ab10000'.match(/../g)!.map((x) => parseInt(x, 16)))).statuses).toEqual([]);
    const text = new TextEncoder().encode('  U the app\r\n');
    const { statuses, rest } = parseStatuses(new Uint8Array([...text, ...statusFrame(s), ...statusFrame(s).subarray(0, 5)]));
    expect(statuses).toEqual([s]);
    expect(rest.length).toBe(5);
    const f = updateFrame(2, 480, new Uint8Array(240).fill(0x55));
    expect(parseFrames(new Uint8Array([...f.subarray(3), ...f])).frames).toEqual([{ what: 2, value: 480, data: new Uint8Array(240).fill(0x55) }]);
  });

  it('goes through, and the CLI is back', async () => {
    const { port, link, tx } = await session();
    const steps: RxUpdateStep[] = [];
    const img = image(50000, 7);
    const r = await updateReceiver(link, img, (step) => steps.at(-1) !== step && steps.push(step), never);
    expect(r).toEqual({ ok: true });
    expect(steps).toEqual(['asking', 'preparing', 'sending', 'checking', 'restarting']);
    expect(port.rxUpdate.running).toBe(hex(img.subarray(0xb0, 0xb8)));
    expect((await tx.version())?.txName).toBeTruthy();
    expect(await updateReceiver(link, img, () => {}, never)).toEqual({ ok: true, message: 'already' });
    await link.close();
  }, 30000);

  it('stopped, it goes on where it was', async () => {
    const { link } = await session();
    const img = image(60000, 9);
    let at = 0;
    const first = await updateReceiver(link, img, (_, sent) => (at = sent), () => at > 20000);
    expect(first).toMatchObject({ ok: false, message: expect.stringMatching(/^stopped/) });
    const sent: number[] = [];
    expect(await updateReceiver(link, img, (step, n) => step === 'sending' && sent.push(n), never)).toEqual({ ok: true });
    expect(sent[0]).toBeGreaterThan(20000);
    await link.close();
  }, 30000);

  it('says why not', async () => {
    const { port, link } = await session();
    expect((await updateReceiver(link, image(20000, 1, 'TetherLRS:Tx:'), () => {}, never)).message).toMatch(/another board/);
    port.rxUpdate.goesBack = true;
    expect((await updateReceiver(link, image(20000, 2), () => {}, never)).message).toMatch(/went back by itself/);
    port.rxConnected = false;
    expect((await updateReceiver(link, image(20000, 3), () => {}, never)).message).toBe('receiver not connected');
    await link.close();
  }, 40000);
});
