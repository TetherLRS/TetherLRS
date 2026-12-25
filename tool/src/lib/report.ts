// The file a user attaches to a bug report: what the radios and the tool say, in one text. It is made here and saved by
// the user, nothing sends it. Bind phrase, link key and whatever tells one device from another stay out of it.

import { BANDS, modeName, type DeviceVersion, type LinkStats } from './device/cli-parse';
import type { Note } from './journal';
import type { History } from './link-metrics';

export interface ReportParts {
  tool: string; // the tool's version
  runsOn: string; // desktop or browser
  at: Date;
  port?: string; // what the radio is connected through, without its serial number
  version?: DeviceVersion;
  answers: { command: string; text: string }[]; // the radio's CLI, as it answered
  stats: History;
  terminal: string[];
  notes: readonly Note[];
}

const OUT = '(left out)';

// phrases: the ones the tool knows, in case one shows up where no pattern looks for it
export function withoutSecrets(text: string, phrases: string[] = []): string {
  let t = text
    .replace(/(bind[ _]?phrase\s*=\s*)\S+/gi, `$1${OUT}`)
    .replace(/(link[ _]?key\s*=\s*)(?!none\b)\S+/gi, `$1${OUT}`)
    .replace(/\b[0-9a-f]{64}\b/gi, OUT) // a link key anywhere else
    .replace(/(\b[AR]TS3\s*=\s*)\d+/gi, `$1${OUT}`) // SiK's NETID is the bind phrase
    .replace(/(NETID\s*=\s*)\d+/gi, `$1${OUT}`)
    .replace(/\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b/gi, OUT) // a chip's MAC address
    .replace(/((?:usbserial|usbmodem)-?)[\w.-]+/gi, `$1${OUT}`); // macOS names a port after the adapter's serial number
  for (const p of phrases) if (p && p !== DEFAULT_PHRASE) t = t.split(p).join(OUT);
  return t;
}

const DEFAULT_PHRASE = 'tlrs.0';

const two = (v: number) => String(v).padStart(2, '0');
const day = (at: Date) => `${at.getFullYear()}-${two(at.getMonth() + 1)}-${two(at.getDate())}`;
const time = (at: Date) => [at.getHours(), at.getMinutes(), at.getSeconds()].map(two).join(':');

const known = (v: number) => (v === 127 ? undefined : v); // no second radio, or a speed without an SNR
const COLUMNS: [string, (s: LinkStats) => number | string | undefined][] = [
  ['LQ', (s) => s.lq],
  ['valid', (s) => s.lqValid],
  ['Rx LQ', (s) => s.rxLq],
  ['RSSI', (s) => s.rssi1],
  ['RSSI2', (s) => known(s.rssi2)],
  ['Rx RSSI', (s) => s.rxRssi],
  ['SNR', (s) => known(s.snr1)],
  ['dBm', (s) => s.txPower],
  ['Rx power', (s) => s.rxPower],
  ['up B/s', (s) => s.bytesTx],
  ['down B/s', (s) => s.bytesRx],
];
const row = (cells: (number | string | undefined)[]) => cells.map((c, i) => String(c ?? '-').padStart(Math.max(COLUMNS[i][0].length, 5) + 1)).join('');
const inUse = (s: LinkStats, version?: string) => (s.mode === undefined ? '' : `  ${modeName(s.mode, version)}${s.band !== undefined ? `, ${BANDS[s.band] ?? s.band}` : ''}`);

// a line a second, the newest last
export function statsTable(stats: History, version?: string): string {
  const lines = [row(COLUMNS.map((c) => c[0]))];
  for (let i = (stats.length + 1) % 2; i < stats.length; i += 2) {
    const s = stats[i];
    if (s) lines.push(row(COLUMNS.map((c) => c[1](s))) + inUse(s, version));
    else if (lines.at(-1) !== '  ...') lines.push('  ...'); // the stream was off
  }
  return lines.join('\n');
}

export function buildReport(r: ReportParts, phrases: string[] = []): string {
  const v = r.version;
  const parts: string[] = [
    'TetherLRS report',
    [
      `tool:      ${r.tool}, ${r.runsOn}`,
      `made:      ${day(r.at)} ${time(r.at)}`,
      `connected: ${v ? (r.port ?? 'yes') : 'no radio'}`,
      ...(v && !v.onlyRx ? [`ground:    ${v.txName}, ${v.txVersion}`] : []),
      ...(v ? [`receiver:  ${v.rxConnected ? `${v.rxName}, ${v.rxVersion}` : 'not connected'}`] : []),
    ].join('\n'),
  ];
  for (const a of r.answers) parts.push(`== ${a.command}\n${a.text.trimEnd()}`);
  if (r.stats.some((s) => s !== undefined)) parts.push(`== the link's last minute\n${statsTable(r.stats, v?.txVersion)}`);
  if (r.terminal.length) parts.push(`== terminal\n${r.terminal.join('\n')}`);
  parts.push(`== the tool\n${r.notes.map((x) => `${time(new Date(x.at))} ${x.text}`).join('\n') || 'nothing yet'}`);
  return withoutSecrets(parts.join('\n\n') + '\n', phrases);
}

// the system and the browser engine out of the user agent: "Windows NT 10.0; Win64; x64, Chrome/159.0.0.0"
export function systemOf(userAgent: string): string {
  const os = /\(([^)]*)\)/.exec(userAgent)?.[1];
  const engine = /(Edg|OPR|Firefox)\/[\d.]+/.exec(userAgent)?.[0] ?? /(Chrome|Version)\/[\d.]+/.exec(userAgent)?.[0];
  return [os, engine].filter(Boolean).join(', ') || userAgent;
}

export const reportName = (at: Date) => `tetherlrs-report-${day(at)}-${time(at).slice(0, 5).replace(':', '')}.txt`;
