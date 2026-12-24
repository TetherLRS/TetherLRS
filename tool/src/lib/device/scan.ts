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
}

// "scan 2401000+1000: 98 97 60 ...", in dBm without the minus
export function parseScanLine(line: string): ScanPass | undefined {
  const m = /^scan (\d+)\+(\d+):((?: \d+)+)\s*$/.exec(line);
  if (!m) return undefined;
  return { firstKHz: parseInt(m[1], 10), stepKHz: parseInt(m[2], 10), dbm: m[3].trim().split(' ').map((v) => -parseInt(v, 10)) };
}

// a ground radio with two bands sends them in turn
export function addPass(bands: ScanBand[], p: ScanPass): ScanBand[] {
  const i = bands.findIndex((b) => b.firstKHz === p.firstKHz && b.usual.length === p.dbm.length);
  if (i < 0) return [...bands, { firstKHz: p.firstKHz, stepKHz: p.stepKHz, passes: 1, usual: p.dbm, most: p.dbm }];
  const b = bands[i];
  const n = b.passes + 1;
  const next = { ...b, passes: n, usual: b.usual.map((v, k) => v + (p.dbm[k] - v) / n), most: b.most.map((v, k) => Math.max(v, p.dbm[k])) };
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
