import { describe, expect, it } from 'vitest';
import { addPass, bandName, busiest, busiestWifi, digitsFor, freeStretch, heardOf, linkOn, mhzOf, parseLinkChannels, parseScanLine, trafficOf, wifiLeftOut, type ScanBand } from './scan';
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

  it('tells the free channels from those with something on them, and how often', () => {
    let b: ScanBand[] = [];
    // a steady one, one that comes and goes, one heard once; the noise moves by some dB
    for (let n = 0; n < 20; n++) b = addPass(b, { firstKHz: 902400, stepKHz: 600, dbm: Array.from({ length: 43 }, (_, i) => (i === 7 ? -60 : i === 20 && n % 4 === 0 ? -50 : i === 30 && !n ? -70 : -104 + ((i + n) % 5))) });
    const at = (i: number) => trafficOf(b[0], i);
    expect([at(7), at(20), at(30), at(0)]).toEqual(['busy', 'some', 'free', 'free']);
    expect(heardOf(b[0], 20)).toBe(0.25);
    expect(busiest(b[0])).toBe(7); // the one always there, not the loudest
    expect(freeStretch(b[0])).toEqual({ from: 21, to: 42 });
    // a band that is loud all over: no channel of it is free
    expect(b[0].usual.length).toBe(43);
    const loud = addPass([], { firstKHz: 902400, stepKHz: 600, dbm: Array(43).fill(-70) })[0];
    expect(trafficOf(loud, 3)).toBe('busy');
    expect(freeStretch(loud)).toBeUndefined();
  });

  it('knows the channels the link uses, as the firmware prints them', () => {
    const l = parseLinkChannels('fhss1 (002)\r\n000  ch: 004  f: 0000865375 kHz  100 %\r\n001  ch: 000  f: 0000863275 kHz  062 %, in place of a disturbed one\r\nfhss2 (001)\r\n000  ch: 005  f: 0002406000 kHz  098 %\r\n');
    expect(l).toEqual([{ khz: 865375, good: 100, swapped: false }, { khz: 863275, good: 62, swapped: true }, { khz: 2406000, good: 98, swapped: false }]);
    const b = addPass([], { firstKHz: 863275, stepKHz: 525, dbm: Array(13).fill(-100) })[0];
    expect(linkOn(b, l).map((c) => c?.good)).toEqual([62, , , , 100, , , , , , , , ,].map((v) => v));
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
    expect((await tx.linkChannels()).length).toBe(6);
    expect(await tx.scan((p) => (bands = addPass(bands, p)), () => (bands[0]?.passes ?? 0) >= 3)).toEqual({ ok: true });
    expect(bands[0].usual.length).toBe(13);
    expect((await tx.version())?.txName).toBeTruthy();
    await link.close();
  }, 15000);
});
