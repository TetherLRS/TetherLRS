import { describe, expect, it } from 'vitest';
import { flightLines, lengthText, lostSpans, parseFlight, parseFlights, rowAt, shownRows, timeMarks, timeText, type FlightRow } from './flights';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';

const row = (s: number, over: Partial<FlightRow> = {}): FlightRow => ({ s, rssi: -60, rxRssi: -62, lq: 100, rxLq: 99, snr: 8, dbm: 10, mode: 'Fast', band: '2.4G', up: 64, down: 640, fresh: 99, gapMs: 0, receivers: 1, ...over });

describe('the flight record', () => {
  it('reads the list, the newest first, or why there is none', () => {
    const text = 'flights>\r\n  1: 45 s, at worst LQ 100 %, RSSI -60 dBm, 0 ms without a frame, link lost 0 times\r\n  2: 1403 s, at worst LQ 82 %, RSSI -98 dBm, 120 ms without a frame, link lost 1 time, now\r\n';
    expect(parseFlights(text)).toEqual([
      { number: 2, seconds: 1403, lq: 82, rssi: -98, gapMs: 120, losses: 1, now: true },
      { number: 1, seconds: 45, lq: 100, rssi: -60, gapMs: 0, losses: 0, now: false },
    ]);
    expect(parseFlights('flights>\r\n  no flight yet\r\n')).toEqual([]);
    expect(parseFlights('flights>\r\nerr: this radio keeps none\r\n')).toMatch(/no room/);
    expect(parseFlights('flights>\r\n  invalid cmd\r\n')).toMatch(/update/);
  });

  // as the firmware prints it (the simulation's "flights" scenario)
  const text = [
    'flight 2>', '  flight 2, GENERIC 2400 TD PA, v2.0.00',
    's,rssi_ground,rssi_aircraft,lq_ground,lq_aircraft,snr_ground,power_dbm,mode,band,bytes_up,bytes_down,fresh,gap_ms,receivers',
    '# 0.0 s: link up, Fast, 2.4G', '0,-60,-60,100,99,12,10,Fast,2.4G,128,256,59,0,1', '1,-95,,98,100,-7,-3,Fast,2.4G,0,0,100,20,1',
    '# 2.4 s: link lost, last heard at -95 dBm', '2,,,0,0,,10,Fast,2.4G,0,0,100,1260,0', '  end, 5 lines', '',
  ];
  it('reads a flight, and knows a cut one', () => {
    const r = parseFlight(text.join('\r\n'))!;
    expect(r).toMatchObject({ number: 2, radio: 'GENERIC 2400 TD PA', version: 'v2.0.00', whole: true });
    expect(r.events).toEqual([{ s: 0, text: 'link up, Fast, 2.4G' }, { s: 2.4, text: 'link lost, last heard at -95 dBm' }]);
    expect(r.rows[1]).toEqual({ s: 1, rssi: -95, rxRssi: undefined, lq: 98, rxLq: 100, snr: -7, dbm: -3, mode: 'Fast', band: '2.4G', up: 0, down: 0, fresh: 100, gapMs: 20, receivers: 1 });
    expect(r.rows[2]).toMatchObject({ rssi: undefined, snr: undefined, receivers: 0 });
    expect(r.csv.split('\n').length).toBe(8);
    expect(parseFlight(text.filter((l) => !l.startsWith('1,')).join('\r\n'))!.whole).toBe(false);
    expect(parseFlight(text.slice(0, 6).join('\r\n'))!.whole).toBe(false);
    expect(parseFlight('flight 9>\r\nerr: no such flight\r\n')).toBeUndefined();
  });

  it('draws it: gaps stay gaps, and a long one loses no moment', () => {
    const rows = Array.from({ length: 100 }, (_, s) => row(s, s >= 40 && s < 48 ? { receivers: 0, rssi: undefined } : {}));
    expect(lostSpans(rows)).toEqual([[40, 48]]);
    expect(flightLines(rows, (r) => r.rssi, [-100, -40], [0, 99], 1000, 200).length).toBe(2);
    const long = Array.from({ length: 20000 }, (_, s) => row(s, s === 12345 ? { lq: 3 } : {}));
    const [line] = flightLines(long, (r) => r.lq, [0, 100], [0, 19999], 1000, 200);
    expect(line.split(' ').length).toBeLessThan(2200);
    expect(line).toContain(',194.0');
    expect(shownRows([...rows, ...Array.from({ length: 60 }, (_, i) => row(100 + i, { receivers: 0 }))]).length).toBe(105);
    expect(rowAt(rows, 41.4)!.s).toBe(41);
  });

  it('tells times', () => {
    expect([timeText(65), timeText(3725), lengthText(65), lengthText(1403), lengthText(9000)]).toEqual(['1:05', '1:02:05', '65 s', '23 min', '2 h 30 min']);
    expect(timeMarks(0, 1403)).toEqual([0, 300, 600, 900, 1200]);
  });

  it('comes from the radio, and stops when asked', async () => {
    const link = new DeviceLink(new DemoSerialPort() as unknown as SerialPort);
    await link.open(115200);
    const tx = new TxSession(link);
    expect(await tx.enterCommandMode()).toBe(true);
    const list = await tx.flights();
    expect(Array.isArray(list) && list.map((f) => [f.number, f.now])).toEqual([[3, true], [2, false], [1, false]]);
    let lines = 0;
    const r = await tx.flight(1, (n) => (lines = n), () => false);
    expect(r?.whole && r.rows.length).toBe(472);
    expect(lines).toBeGreaterThan(100);
    expect(await tx.flight(2, () => {}, () => true)).toBeUndefined();
    expect(await tx.flight(9, () => {}, () => false)).toBeUndefined();
    await link.close();
  }, 20000);
});
