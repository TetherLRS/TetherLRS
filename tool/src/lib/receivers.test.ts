import { describe, expect, it } from 'vitest';
import { parseRxList, parseStatsLine } from './device/cli-parse';
import { newcomer, receiversOf } from './receivers';

const list = parseRxList('  *0: GENERIC 2400, v2.0.00, LQ 098 %, RSSI -061 dBm\r\n   1: GENERIC 2400, v2.0.00, LQ 090 %, RSSI -070 dBm\r\n   2: not connected\r\n');
const live = (mp: string) => parseStatsLine(`98(100),097, -061/-127,-063,  008/ 000; 00120, 00410; mp ${mp};`)!;

describe('several receivers', () => {
  it('tells boards of one kind apart', () => {
    const r = receiversOf(3, list, undefined, { 1: 'Rover' });
    expect(r.map((x) => x.title)).toEqual(['Receiver 0', 'Rover', 'Receiver 2']);
    expect(r.map((x) => x.connected)).toEqual([true, true, false]);
    expect(r[1]).toMatchObject({ board: 'GENERIC 2400', lq: 90, rssi: -70, selected: false });
  });

  it('believes the stats before the list', () => {
    const r = receiversOf(3, list, live('0:- 1*085/-077 2:070/-090'), {});
    expect(r.map((x) => x.connected)).toEqual([false, true, true]);
    expect(r.map((x) => x.selected)).toEqual([false, true, false]);
    expect(r[0].lq).toBeUndefined();
    expect(r[1].lq).toBe(85);
  });

  it('asks again for one that came later', () => {
    expect(newcomer(list, live('0*098/-062 1:090/-070 2:-'))).toBe(false);
    expect(newcomer(list, live('0*098/-062 1:090/-070 2:070/-090'))).toBe(true);
    expect(newcomer(list, undefined)).toBe(false);
  });

  it('is nothing with one receiver', () => {
    expect(receiversOf(1, [], undefined, {})).toEqual([]);
  });
});
