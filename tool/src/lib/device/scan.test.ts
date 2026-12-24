import { describe, expect, it } from 'vitest';
import { addPass, bandName, busiestWifi, digitsFor, mhzOf, parseScanLine, wifiLeftOut, type ScanBand } from './scan';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';

const line = (dbm: number[], at = '2401000+1000') => `scan ${at}: ${dbm.map((v) => -v).join(' ')}`;
const band = (level: (mhz: number) => number) => Array.from({ length: 80 }, (_, i) => level(2401 + i));

describe('the channel scan', () => {
  it('reads a pass, and nothing else', () => {
    expect(parseScanLine('scan 863275+525: 98 97 60')).toEqual({ firstKHz: 863275, stepKHz: 525, dbm: [-98, -97, -60] });
    expect(parseScanLine('scan>')).toBeUndefined();
    expect(parseScanLine('  scan stopped, the link starts again')).toBeUndefined();
  });

  it('keeps what it usually was and the most, for each band', () => {
    let b: ScanBand[] = [];
    for (const l of ['scan 863275+525: 100 90', 'scan 2401000+1000: 90 90 90', 'scan 863275+525: 100 60', 'scan 863275+525: 97 90']) b = addPass(b, parseScanLine(l)!);
    expect(b.map(bandName)).toEqual(['868 MHz', '2.4 GHz']);
    expect(b[0]).toMatchObject({ passes: 3, usual: [-99, -80], most: [-97, -60] });
    expect(mhzOf(b[0], 1)).toBeCloseTo(863.8);
  });

  it('finds the WiFi, not in an empty band and not in another one', () => {
    const wifi = (channel: number) => addPass([], parseScanLine(line(band((mhz) => (Math.abs(mhz - 2407 - 5 * channel) <= 10 ? -60 : -100))))!)[0];
    for (const c of [1, 6, 11, 13]) expect(busiestWifi(wifi(c))).toBe(c);
    expect(busiestWifi(addPass([], parseScanLine(line(band((mhz) => -100 + (mhz % 3))))!)[0])).toBeUndefined();
    expect(busiestWifi(addPass([], parseScanLine(line([-50, -100], '902400+600'))!)[0])).toBeUndefined();
  });

  it('knows which WiFi channel the Bind Phrase leaves out', () => {
    expect(['tlrs.0', 'tlrs.1', 'tlrs.7', 'tlrs.3', 'tlrs.9'].map(wifiLeftOut)).toEqual([undefined, 1, 6, 11, 13]);
    expect(['tlrs.a', 'tlrs.b', 'tlrs._', 'tlrs..'].map(wifiLeftOut)).toEqual([undefined, 1, 1, 13]);
    for (const c of [1, 6, 11, 13]) for (const d of digitsFor(c)) expect(wifiLeftOut(`tlrs.${d}`)).toBe(c);
  });

  it('runs until it is stopped, and the CLI goes on', async () => {
    const port = new DemoSerialPort();
    const link = new DeviceLink(port as unknown as SerialPort);
    await link.open(57600);
    const tx = new TxSession(link);
    await tx.enterCommandMode();
    let bands: ScanBand[] = [];
    expect(await tx.scan((p) => (bands = addPass(bands, p)), () => (bands[0]?.passes ?? 0) >= 3)).toEqual({ ok: true });
    expect(bands[0].usual.length).toBe(13);
    expect((await tx.version())?.txName).toBeTruthy();
    await link.close();
  }, 15000);
});
