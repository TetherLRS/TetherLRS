import { describe, expect, it } from 'vitest';
import type { LinkStats } from './device/cli-parse';
import { JOURNAL_MAX, journal, note } from './journal';
import { buildReport, reportName, statsTable, systemOf, withoutSecrets, type ReportParts } from './report';

const KEY = '00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff';
const sample: LinkStats = { lq: 98, lqValid: 100, rxLq: 97, rssi1: -61, rssi2: -127, rxRssi: -63, snr1: 8, snr2: 0, bytesTx: 120, bytesRx: 1410, mode: 6, band: 2 };

const parts = (p: Partial<ReportParts> = {}): ReportParts => ({
  tool: '2.0.0', runsOn: 'desktop app', at: new Date(2026, 11, 24, 3, 5, 9), answers: [], stats: [], terminal: [], notes: [], ...p,
});

describe('what stays out of a report', () => {
  it('the bind phrase, wherever it is said', () => {
    expect(withoutSecrets('  Bind Phrase = abc.12 /e6')).toBe('  Bind Phrase = (left out) /e6');
    expect(withoutSecrets('> p BIND_PHRASE=abc.12')).toBe('> p BIND_PHRASE=(left out)');
    expect(withoutSecrets('it answered abc.12?', ['abc.12'])).toBe('it answered (left out)?');
    expect(withoutSecrets('v2 tlrs.0', ['tlrs.0'])).toBe('v2 tlrs.0'); // the factory one tells nothing
  });

  it('its SiK number', () => {
    expect(withoutSecrets('> ATS3=137\n> RTS3 = 137\nS3:NETID=137')).toBe('> ATS3=(left out)\n> RTS3 = (left out)\nS3:NETID=(left out)');
    expect(withoutSecrets('> ATS4=14')).toBe('> ATS4=14');
  });

  it('the link key', () => {
    expect(withoutSecrets(`> linkkey = ${KEY}`)).toBe('> linkkey = (left out)');
    expect(withoutSecrets(`key ${KEY.toUpperCase()} there`)).toBe('key (left out) there');
    expect(withoutSecrets('> linkkey = none\n  link key: set')).toBe('> linkkey = none\n  link key: set');
  });

  it('what tells one device from another', () => {
    expect(withoutSecrets('MAC: 24:0a:c4:9b:11:7e')).toBe('MAC: (left out)');
    expect(withoutSecrets('/dev/cu.usbserial-A50285BI, FTDI')).toBe('/dev/cu.usbserial-(left out), FTDI');
    expect(withoutSecrets('COM11, FT232R')).toBe('COM11, FT232R');
  });
});

describe('the report', () => {
  it('says what is connected and what it answered', () => {
    const text = buildReport(
      parts({
        port: 'COM11, FTDI',
        version: { txName: 'DAKEFPV 2400 NANO', txVersion: 'v2.0', rxConnected: true, rxName: 'GENERIC 2400', rxVersion: 'v2.0' },
        answers: [{ command: 'pl', text: '  Bind Phrase = abc.12\n  Mode = Auto [10]\n' }, { command: 'log', text: '  up 3.0 s' }],
        stats: [sample],
        terminal: ['> v'],
        notes: [{ at: new Date(2026, 11, 24, 3, 5, 1).getTime(), text: 'Saved' }],
      }),
      ['abc.12'],
    );
    expect(text).toContain('made:      2026-12-24 03:05:09');
    expect(text).toContain('connected: COM11, FTDI\nground:    DAKEFPV 2400 NANO, v2.0\nreceiver:  GENERIC 2400, v2.0');
    expect(text).toContain('== pl\n  Bind Phrase = (left out)\n  Mode = Auto [10]\n\n== log\n  up 3.0 s\n');
    expect(text).toContain('03:05:01 Saved');
    expect(text).not.toContain('abc.12');
  });

  it('is one without a radio too', () => {
    const text = buildReport(parts());
    expect(text).toContain('connected: no radio');
    expect(text).not.toContain('last minute');
  });

  it('has the link a line a second, and the gaps', () => {
    const lines = statsTable([sample, sample, sample, undefined, undefined, undefined, undefined, sample]).split('\n');
    expect(lines).toHaveLength(4);
    expect(lines[1]).toMatch(/^ +98 +100 +97 +-61 .* 120 +1410 {2}Long, 868 MHz$/);
    expect(lines[2]).toBe('  ...');
    expect(lines[0].length).toBe(lines[1].indexOf('  Long'));
  });

  it('names the system and the browser in short', () => {
    expect(systemOf('Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/159.0.0.0 Safari/537.36 Edg/159.0.0.0')).toBe('Windows NT 10.0; Win64; x64, Edg/159.0.0.0');
    expect(systemOf('Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko)')).toBe('Macintosh; Intel Mac OS X 10_15_7');
  });

  it('is named after the day and the minute', () => {
    expect(reportName(new Date(2026, 0, 5, 7, 4))).toBe('tetherlrs-report-2026-01-05-0704.txt');
  });

  it('the journal keeps the newest', () => {
    for (let i = 0; i <= JOURNAL_MAX; i++) note(`line ${i}`);
    note('');
    expect(journal()).toHaveLength(JOURNAL_MAX);
    expect(journal().at(-1)?.text).toBe(`line ${JOURNAL_MAX}`);
  });
});
