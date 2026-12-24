// The link history of a 2.0 ground radio (its commands "history" and "history N"): how the link was in each second.

export interface Session {
  number: number;
  seconds: number;
  lq: number; // at worst, of both ways
  rssi: number;
  gapMs: number;
  losses: number;
  now: boolean; // it goes on
}

export interface SessionRow {
  s: number;
  rssi?: number; // here, and at the receiver; undefined without a link
  rxRssi?: number;
  lq: number;
  rxLq: number;
  snr?: number;
  dbm: number;
  mode: string;
  band: string;
  up: number;
  down: number;
  fresh: number;
  gapMs: number;
  receivers: number; // 0: no link
}

export interface SessionRecord {
  number: number;
  radio: string;
  version: string;
  rows: SessionRow[];
  events: { s: number; text: string }[];
  whole: boolean; // as many lines came as the radio says it sent
  csv: string; // as it came, for a file
}

// "  12: 1403 s, at worst LQ 82 %, RSSI -98 dBm, 120 ms without a frame, link lost 2 times, now"
const LINE = /^\s*(\d+): (\d+) s, at worst LQ (\d+) %, RSSI (-?\d+) dBm, (\d+) ms without a frame, link lost (\d+) times?(, now)?\s*$/;

// the newest first; a text where the radio has none to tell of
export function parseHistory(text: string): Session[] | string {
  if (/invalid cmd/.test(text)) return 'This firmware keeps no history: update the ground radio.';
  if (/err: this radio keeps none/.test(text)) return 'This ground radio has no room for a history.';
  const sessions: Session[] = [];
  for (const line of text.split('\n')) {
    const m = LINE.exec(line);
    if (m) sessions.push({ number: +m[1], seconds: +m[2], lq: +m[3], rssi: +m[4], gapMs: +m[5], losses: +m[6], now: !!m[7] });
  }
  return sessions.reverse();
}

export function parseSession(text: string): SessionRecord | undefined {
  const lines = text.replace(/\r/g, '').split('\n');
  const head = lines.map((l) => /^\s*session (\d+), (.+), (v\d\S*)$/.exec(l)).find((m) => m);
  const at = lines.findIndex((l) => l.startsWith('s,rssi_ground,'));
  if (!head || at < 0) return undefined;
  const rows: SessionRow[] = [];
  const events: SessionRecord['events'] = [];
  const kept: string[] = [];
  let whole = false;
  const num = (t: string) => (t === '' ? undefined : +t);
  for (const l of lines.slice(at + 1)) {
    const end = /^\s*end, (\d+) lines$/.exec(l);
    if (end) {
      whole = +end[1] === kept.length;
      break;
    }
    const e = /^#\s*(\d+\.\d) s: (.*)$/.exec(l);
    if (e) {
      events.push({ s: +e[1], text: e[2] });
      kept.push(l);
      continue;
    }
    const f = l.split(',');
    if (f.length !== 14 || !/^\d+$/.test(f[0])) continue;
    kept.push(l);
    rows.push({
      s: +f[0], rssi: num(f[1]), rxRssi: num(f[2]), lq: +f[3], rxLq: +f[4], snr: num(f[5]), dbm: +f[6],
      mode: f[7], band: f[8], up: +f[9], down: +f[10], fresh: +f[11], gapMs: +f[12], receivers: +f[13],
    });
  }
  const csv = [`# session ${head[1]}, ${head[2]}, ${head[3]}`, lines[at], ...kept, ''].join('\n');
  return { number: +head[1], radio: head[2], version: head[3], rows, events, whole, csv };
}

export function timeText(s: number): string {
  const two = (v: number) => String(v).padStart(2, '0');
  const [h, m, r] = [Math.floor(s / 3600), Math.floor(s / 60) % 60, Math.floor(s) % 60];
  return h ? `${h}:${two(m)}:${two(r)}` : `${m}:${two(r)}`;
}

export function lengthText(s: number): string {
  if (s < 120) return `${s} s`;
  const min = Math.round(s / 60);
  return min < 120 ? `${min} min` : `${Math.floor(min / 60)} h ${min % 60} min`;
}

//-- For the graphs

// a session ends with the link lost: of that only the beginning is shown
export function shownRows(rows: SessionRow[]): SessionRow[] {
  const last = rows.findLastIndex((r) => r.receivers > 0);
  return rows.slice(0, last + 6);
}

// from and to of the times without a link
export function lostSpans(rows: SessionRow[]): [number, number][] {
  const out: [number, number][] = [];
  rows.forEach((r, i) => {
    if (r.receivers) return;
    const to = rows[i + 1]?.s ?? r.s + 1;
    if (i && !rows[i - 1].receivers) out[out.length - 1][1] = to;
    else out.push([r.s, to]);
  });
  return out;
}

// one line per run of seconds that have a value. A long session has more seconds than the graph has columns: of each
// column the first, the least and the most are drawn, so no moment is lost
export function sessionLines(rows: SessionRow[], get: (r: SessionRow) => number | undefined, [lo, hi]: [number, number], [s0, s1]: [number, number], w: number, h: number): string[] {
  const span = Math.max(1, s1 - s0);
  const point = (s: number, v: number) => `${(((s - s0) / span) * w).toFixed(1)},${(h - ((Math.min(hi, Math.max(lo, v)) - lo) / (hi - lo)) * h).toFixed(1)}`;
  const runs: { s: number; v: number }[][] = [];
  let last = -Infinity;
  for (const r of rows) {
    const v = r.receivers ? get(r) : undefined;
    if (v === undefined) {
      last = -Infinity;
      continue;
    }
    if (r.s - last > 5) runs.push([]);
    runs[runs.length - 1].push({ s: r.s, v });
    last = r.s;
  }
  const columns = 700;
  return runs.map((run) => {
    let points = run;
    if (rows.length > 2 * columns) {
      const by = new Map<number, { s: number; v: number }[]>();
      for (const p of run) {
        const c = Math.floor(((p.s - s0) / span) * columns);
        by.set(c, [...(by.get(c) ?? []), p]);
      }
      points = [...by.values()].flatMap((ps) => {
        const least = ps.reduce((a, b) => (b.v < a.v ? b : a));
        const most = ps.reduce((a, b) => (b.v > a.v ? b : a));
        return [...new Set([ps[0], least, most])].sort((a, b) => a.s - b.s);
      });
    }
    const out = points.map((p) => point(p.s, p.v));
    return out.length === 1 ? `${out[0]} ${out[0]}` : out.join(' ');
  });
}

// round times, about six of them
export function timeMarks(s0: number, s1: number): number[] {
  const step = [5, 10, 30, 60, 120, 300, 600, 1200, 1800, 3600].find((v) => (s1 - s0) / v <= 7) ?? 7200;
  const out: number[] = [];
  for (let t = Math.ceil(s0 / step) * step; t <= s1; t += step) out.push(t);
  return out;
}

export function rowAt(rows: SessionRow[], s: number): SessionRow | undefined {
  let best: SessionRow | undefined;
  for (const r of rows) if (!best || Math.abs(r.s - s) < Math.abs(best.s - s)) best = r;
  return best;
}
