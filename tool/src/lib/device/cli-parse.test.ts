import { describe, expect, it } from 'vitest';
import { cliName, parseCustomPlan, parseLinkKey, parseParamLine, parseParamList, parseParamOptions, parseRxList, parseRxVersion, parseStatsLine, parseVersion } from './cli-parse';

describe("a receiver's own settings session", () => {
  it('answers v with its device and version, as rx_cli.h prints them', () => {
    expect(parseRxVersion('v\r\n>\r\n  Rx: DAKEFPV 2400 NANO, v1.4.05\r\n')).toEqual({
      txName: '',
      txVersion: '',
      rxName: 'DAKEFPV 2400 NANO',
      rxVersion: 'v1.4.05',
      rxConnected: true,
      onlyRx: true,
    });
    expect(parseRxVersion('  Tx: GENERIC 2400, v1.4.05\r\n')).toBeUndefined();
  });
});

describe('parameter lines, as cli.h print_param() writes them', () => {
  it('list value with its index', () => {
    expect(parseParamLine('  Mode = Medium [1]\r')).toMatchObject({ name: 'Mode', group: 'common', kind: 'list', text: 'Medium', index: 1, unchangeable: false });
  });
  it('indices from 10 up come as numbers, before 2.0 as the characters after 9', () => {
    expect(parseParamLine('  Mode = Auto [10]')).toMatchObject({ text: 'Auto', index: 10 });
    expect(parseParamLine('  Tx Power = 14 [:]')?.index).toBe(10);
    expect(parseParamLine('  Rx Power = 16 [<]')?.index).toBe(12);
  });
  it('unchangeable and unavailable', () => {
    expect(parseParamLine('  Tx Diversity = antenna1 [1](unchangeable)')).toMatchObject({ group: 'tx', index: 1, unchangeable: true });
    expect(parseParamLine('  Tx Buzzer = - (unavailable)')).toMatchObject({ unavailable: true, text: '' });
  });
  it('bind phrase, with the 2.4 GHz except note dropped', () => {
    expect(parseParamLine('  Bind Phrase = tlrs.0 /e6')).toMatchObject({ kind: 'phrase', text: 'tlrs.0' });
  });
  it('Rx Count belongs to the ground radio, with the common parameters', () => {
    expect(parseParamLine('  Rx Count = 3 [2]')).toMatchObject({ group: 'common', index: 2 });
    expect(parseParamLine('  Rx Slot = 1 [1]')).toMatchObject({ group: 'rx' });
  });
  it('int8 value with unit', () => {
    expect(parseParamLine('  Rx FS Ch3 = -120 %')).toMatchObject({ group: 'rx', kind: 'value', text: '-120 %' });
  });
  it('other lines are not parameters', () => {
    expect(parseParamLine('ConfigId:0')).toBeUndefined();
    expect(parseParamLine('warn: receiver not connected')).toBeUndefined();
    expect(parseParamLine('pl>')).toBeUndefined();
    expect(parseParamLine('  0 = Fast')).toBeUndefined(); // option lines have a one-character "name"
  });
  it('a whole pl output', () => {
    const list = parseParamList('pl>\r\nConfigId:0\r\n  Bind Phrase = tlrs.0\r\n  Mode = FSK [4]\r\n  Region = EU [1]\r\n');
    expect(list.map((p) => p.name)).toEqual(['Bind Phrase', 'Mode', 'Region']);
  });
});

describe('options, versions, stats', () => {
  it('list options with their indices', () => {
    const o = parseParamOptions('ConfigId:0\r\n  Mode = FSK [4]\r\n  4 = FSK\r\n  6 = 18 Hz\r\n  7 = LR\r\n');
    expect(o.list).toEqual([{ index: 4, text: 'FSK' }, { index: 6, text: '18 Hz' }, { index: 7, text: 'LR' }]);
  });
  it('int8 min and max', () => {
    expect(parseParamOptions('  Rx FS Ch1 = 0 %\r\n  min: -120\r\n  max:  120\r\n')).toEqual({ min: -120, max: 120 });
  });
  it('version with and without receiver', () => {
    expect(parseVersion('  Tx: DAKEFPV 900 MAX 1W TX, v1.4.05\r\n  Rx: DAKEFPV 900 NANOPRO, v1.4.05\r\n')).toEqual({
      txName: 'DAKEFPV 900 MAX 1W TX', txVersion: 'v1.4.05', rxName: 'DAKEFPV 900 NANOPRO', rxVersion: 'v1.4.05', rxConnected: true,
    });
    expect(parseVersion('  Tx: X, v1.4.05\r\n  Rx: receiver not connected\r\n')?.rxConnected).toBe(false);
  });
  it('stats line in the firmware number formats, with the EU counters', () => {
    expect(parseStatsLine('098(100),097, -061/-127,-063,  008/ 000; 00120, 00410; cca 0000000003, lim 0000000002;')).toEqual({
      lq: 98, lqValid: 100, rxLq: 97, rssi1: -61, rssi2: -127, rxRssi: -63, snr1: 8, snr2: 0, bytesTx: 120, bytesRx: 410, ccaBusy: 3, limited: 2,
    });
    expect(parseStatsLine('100(100),100, -040/-127,-041,  010/ 000; 00000, 00000;')?.ccaBusy).toBeUndefined();
    // the power the Tx transmits with, after the EU counters when they are there
    expect(parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018;')?.txPower).toBe(-18);
    expect(parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018; rxp 100 mW;')).toMatchObject({ txPower: -18, rxPower: '100 mW' });
    expect(parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018; rxp -;')?.rxPower).toBeUndefined();
    expect(parseStatsLine('098(100),097, -061/-127,-063,  008/ 000; 00120, 00410; cca 0000000003, lim 0000000002; pwr  012;')).toMatchObject({ ccaBusy: 3, txPower: 12 });
    expect(parseStatsLine('  starts streaming stats')).toBeUndefined();
    // a 2.0 Tx ends with the scheme the pair runs
    expect(parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018; rxp 100 mW; sch 2;')).toMatchObject({ scheme: 2 });
    // and, each when it applies: the mode and band in use with Mode = auto, the bonded lanes, the antennas, the receivers
    const s = parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018; rxp 100 mW; sch 3; mode 002; band 0; lanes 2; ant 098/095; mp 0*098/-061 1:095/-070 2:-;');
    expect(s).toMatchObject({ scheme: 3, mode: 2, band: 0, lanes: 2, ant: [98, 95] });
    expect(s?.mp).toEqual([{ slot: 0, selected: true, lq: 98, rssi: -61 }, { slot: 1, selected: false, lq: 95, rssi: -70 }, { slot: 2, selected: false }]);
    expect(parseStatsLine('098(100),096, -029/ 127,-071,  009/ 127; 00000, 00000; pwr -018; rxp 100 mW; sch 1;')?.mp).toBeUndefined();
  });
  it('the receivers of a multipoint Tx, as rxlist prints them', () => {
    const l = parseRxList('rxlist\r\n  *0: DAKEFPV 900 NANOPRO, v2.0-dev, LQ 098 %, RSSI -061 dBm\r\n   1: setup pending, LQ 095 %, RSSI -070 dBm\r\n   2: not connected\r\n');
    expect(l).toEqual([
      { slot: 0, selected: true, connected: true, name: 'DAKEFPV 900 NANOPRO', version: 'v2.0-dev', lq: 98, rssi: -61 },
      { slot: 1, selected: false, connected: true, lq: 95, rssi: -70 },
      { slot: 2, selected: false, connected: false },
    ]);
  });
  it('the link key and the custom plan, as cli.h answers', () => {
    expect(parseLinkKey('linkkey\r\n>\r\n  link key: not set\r\n')).toBe(false);
    expect(parseLinkKey('  link key: set, pstore keeps it, the receiver needs the same')).toBe(true);
    expect(parseLinkKey('  link key: cleared, pstore keeps it')).toBe(false);
    expect(parseLinkKey('err: 64 hex digits, or none')).toBeUndefined();
    expect(parseCustomPlan('  custom plan: 869525 kHz centre, 250 kHz span, LBT on, 27 dBm max\r\n  2 channel(s) of 125 kHz in the current mode\r\n')).toEqual({
      centreKHz: 869525, spanKHz: 250, lbt: true, maxDbm: 27, channels: 2, bwKHz: 125,
    });
    expect(parseCustomPlan('  custom plan: 915000 kHz centre, 2000 kHz span, no LBT, 20 dBm max')).toMatchObject({ lbt: false, maxDbm: 20 });
    expect(parseCustomPlan('  custom plan: 869525 kHz centre, 250 kHz span, LBT on, 27 dBm (501 mW) max')).toMatchObject({ lbt: true, maxDbm: 27 });
    expect(parseCustomPlan('err: the span is 25 kHz up to the band\'s width')).toBeUndefined();
  });
  it('CLI names', () => {
    expect(cliName('Tx Ser Baudrate')).toBe('TX_SER_BAUDRATE');
  });
});
