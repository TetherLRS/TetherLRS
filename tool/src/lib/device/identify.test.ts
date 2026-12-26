import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { ReceiverPort } from '../serial/test-receiver';
import { identifyTx, recognise } from './identify';

// a port where nothing answers, as an adapter with no radio behind it
class SilentPort {
  readable: ReadableStream<Uint8Array> | null = null;
  writable: WritableStream<Uint8Array> | null = null;
  opens: number[] = [];
  async open(o: SerialOptions) {
    this.opens.push(o.baudRate);
    this.readable = new ReadableStream<Uint8Array>();
    this.writable = new WritableStream<Uint8Array>();
  }
  async close() {
    this.readable = this.writable = null;
  }
  getInfo() {
    return {};
  }
}

describe('recognising a TetherLRS Tx on a port', () => {
  it('finds the demo Tx and leaves it in data mode', async () => {
    const demo = new DemoSerialPort();
    expect(await identifyTx(demo as unknown as SerialPort)).toEqual({ txName: 'DAKEFPV 900 MAX 1W TX', txVersion: 'v2.0-RC1', baud: 115200 });
    expect((demo as unknown as { command: boolean }).command).toBe(false);
  }, 15000);

  it('tries the remembered baud first, then gives up after all of them', async () => {
    const port = new SilentPort();
    expect(await identifyTx(port as unknown as SerialPort, 230400)).toBeUndefined();
    expect(port.opens).toEqual([230400, 115200, 57600]);
  }, 20000);

  it('a receiver in transparent mode, which says nothing on its own, is asked and gets no "+++"', async () => {
    const port = new ReceiverPort(20000);
    expect(await recognise(port as unknown as SerialPort)).toEqual({ role: 'Rx' });
    expect(port.other).toBe(0);
  }, 10000);

  it('a receiver where a Tx was the last time is found too', async () => {
    expect(await recognise(new ReceiverPort(20000) as unknown as SerialPort, 115200)).toEqual({ role: 'Rx' });
  }, 20000);

  it('a port with nothing behind it is given up before the page stops waiting', async () => {
    const start = performance.now();
    expect(await recognise(new SilentPort() as unknown as SerialPort)).toBeUndefined();
    expect(performance.now() - start).toBeLessThan(14000);
  }, 20000);
});
