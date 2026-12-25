// The channel scan of a 2.0 Tx (its "scan" command): how loud it is on each channel of the band while the link stands
// still. A line per pass, for a while: what it usually was and the most it was are worked out here.

export interface ScanPass {
  firstKHz: number;
  stepKHz: number;
  dbm: number[]; // the loudest on each channel in this pass
}

export interface ScanBand {
  firstKHz: number;
  stepKHz: number;
  passes: number;
  usual: number[]; // the passes' average
  most: number[];
  heard: number[]; // passes with something on it, not only noise
}

// a channel the link hops over, from "listfreqs"
export interface LinkChannel {
  khz: number;
  good?: number; // % of the frames there that arrived, over some ten rounds
  swapped?: boolean; // it took the place of a disturbed one
}

// "scan 2401000+1000: 98 97 60 ...", in dBm without the minus
export function parseScanLine(line: string): ScanPass | undefined {
  const m = /^scan (\d+)\+(\d+):((?: \d+)+)\s*$/.exec(line);
  if (!m) return undefined;
  return { firstKHz: parseInt(m[1], 10), stepKHz: parseInt(m[2], 10), dbm: m[3].trim().split(' ').map((v) => -parseInt(v, 10)) };
}

// "005  ch: 012  f: 0000869575 kHz  098 %, in place of a disturbed one"
export function parseLinkChannels(text: string): LinkChannel[] {
  return [...text.matchAll(/^ *\d+  ch: *\d+  f: *(\d+) kHz(?: +(\d+) %(, in place)?)?/gm)].map((m) => ({ khz: parseInt(m[1], 10), good: m[2] ? parseInt(m[2], 10) : undefined, swapped: !!m[3] }));
}

// more than the noise of this pass, which the quietest channels tell
const OVER_NOISE_DB = 8;
const something = (dbm: number[]) => {
  const noise = Math.min(-90, [...dbm].sort((a, b) => a - b)[Math.floor(dbm.length / 10)]);
  return dbm.map((v) => (v >= noise + OVER_NOISE_DB ? 1 : 0));
};

// a ground radio with two bands sends them in turn
export function addPass(bands: ScanBand[], p: ScanPass): ScanBand[] {
  const i = bands.findIndex((b) => b.firstKHz === p.firstKHz && b.usual.length === p.dbm.length);
  if (i < 0) return [...bands, { firstKHz: p.firstKHz, stepKHz: p.stepKHz, passes: 1, usual: p.dbm, most: p.dbm, heard: something(p.dbm) }];
  const b = bands[i];
  const n = b.passes + 1;
  const now = something(p.dbm);
  const next = { ...b, passes: n, heard: b.heard.map((v, k) => v + now[k]), usual: b.usual.map((v, k) => v + (p.dbm[k] - v) / n), most: b.most.map((v, k) => Math.max(v, p.dbm[k])) };
  return bands.map((x, k) => (k === i ? next : x));
}

export function bandName(b: ScanBand): string {
  const mhz = b.firstKHz / 1000;
  if (mhz > 2000) return '2.4 GHz';
  if (mhz > 900) return '915 MHz';
  if (mhz > 865) return '866 MHz';
  if (mhz > 800) return '868 MHz';
  return mhz > 433 ? '433 MHz' : '430 MHz';
}

export const mhzOf = (b: ScanBand, i: number) => (b.firstKHz + b.stepKHz * i) / 1000;

//-- what it says of a channel

export type Traffic = 'free' | 'some' | 'busy';
export const heardOf = (b: ScanBand, i: number) => b.heard[i] / b.passes;
export const trafficOf = (b: ScanBand, i: number): Traffic => (heardOf(b, i) >= 0.5 ? 'busy' : heardOf(b, i) >= 0.1 ? 'some' : 'free');

// the most channels side by side that are free
export function freeStretch(b: ScanBand): { from: number; to: number } | undefined {
  let best: { from: number; to: number } | undefined;
  for (let i = 0; i < b.usual.length; i++) {
    let k = i;
    while (k < b.usual.length && trafficOf(b, k) === 'free') k++;
    if (k > i && (!best || k - i > best.to - best.from + 1)) best = { from: i, to: k - 1 };
    i = k;
  }
  return best;
}

// the one with the most on it: how often counts first, then how loud
export function busiest(b: ScanBand): number {
  const score = (i: number) => heardOf(b, i) * 1000 + b.usual[i];
  return b.usual.reduce((best, _, i) => (score(i) > score(best) ? i : best), 0);
}

// the link's channel at each place of the band: a region's plan does not have the band's own steps
export function linkOn(b: ScanBand, link: LinkChannel[]): (LinkChannel | undefined)[] {
  return b.usual.map((_, i) => link.find((c) => Math.abs(c.khz - (b.firstKHz + b.stepKHz * i)) * 2 <= b.stepKHz));
}

//-- WiFi, in the 2.4 GHz band

export const WIFI_CHANNELS = [1, 6, 11, 13];
export const wifiMHz = (channel: number) => 2407 + 5 * channel;
export const WIFI_HALF_MHZ = 11;

// the link leaves one WiFi channel out, which the last character of the Bind Phrase picks (except_from_bindphrase() in
// the firmware); undefined: none
const PHRASE_CHARS = 'abcdefghijklmnopqrstuvwxyz0123456789_#-.';
export function wifiLeftOut(bindPhrase: string | undefined): number | undefined {
  const c = bindPhrase?.[5];
  if (!c) return undefined;
  const n = /\d/.test(c) ? parseInt(c, 10) : Math.max(0, PHRASE_CHARS.indexOf(c));
  return [undefined, ...WIFI_CHANNELS][n % 5];
}

// the digits that leave a WiFi channel out
export const digitsFor = (channel: number) => {
  const n = WIFI_CHANNELS.indexOf(channel) + 1;
  return [n, n + 5];
};

// the WiFi channel with the most on it, when it stands out from the quiet part of the band
export function busiestWifi(b: ScanBand): number | undefined {
  if (b.firstKHz < 2000000) return undefined;
  const sorted = [...b.usual].sort((x, y) => x - y);
  const quiet = sorted[Math.floor(sorted.length / 10)];
  let best: { channel: number; dbm: number } | undefined;
  for (const channel of WIFI_CHANNELS) {
    const on = b.usual.filter((_, i) => Math.abs(mhzOf(b, i) - wifiMHz(channel)) <= 8); // a WiFi signal's flat part
    const dbm = on.reduce((s, v) => s + v, 0) / on.length;
    if (!best || dbm > best.dbm) best = { channel, dbm };
  }
  return best && best.dbm >= quiet + 6 ? best.channel : undefined;
}
