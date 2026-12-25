// What the Link page and the Device page's overview show from the Tx's stats lines.

import type { LinkStats } from './device/cli-parse';

export type Series = { name: string; values: (number | undefined)[] };
export type Metric = {
  key: string;
  title: string;
  unit: string;
  readout: { name: string; text: string }[];
  series: Series[];
  floor?: number; // the scale never goes past these
  ceil?: number;
  span: number; // the smallest range shown, so noise does not fill the graph
};

const ok = (v: number | undefined) => (v === undefined || v === 127 || v === -127 ? undefined : v);
const fmt = (v: number | undefined, unit: string) => (v === undefined ? '–' : `${v} ${unit}`);
export const mwText = (dbm: number) => {
  const v = Math.pow(10, dbm / 10);
  return v < 1 ? `${v.toFixed(2)} mW` : `${Math.round(v)} mW`;
};
const mw = mwText;
// the receiver's power comes as its Rx Power option names it: "10 mW", "0.02 mW"
export const optionDbm = (name: string | undefined) => {
  const m = /^(\d+(?:\.\d+)?) mW$/.exec(name ?? '');
  return m ? Math.round(10 * Math.log10(Number(m[1]))) : undefined;
};

// a sample per half second; undefined where the stream was off (another page open), drawn as a gap
export type History = (LinkStats | undefined)[];

// with several receivers a sample is of the one selected then; the others' LQ and signal are in its mp
const selectedIn = (s: LinkStats | undefined) => s?.mp?.find((m) => m.selected)?.slot;

// the samples of the receiver selected now: those from before a change are another one's
export function ofSelected(stats: History): History {
  const slot = selectedIn(stats.findLast((s) => s !== undefined));
  return slot === undefined ? stats : stats.map((s) => (selectedIn(s) === slot ? s : undefined));
}

export function linkMetrics(all: History): Metric[] {
  const stats = ofSelected(all);
  const last = stats.findLast((s) => s !== undefined);
  const rxDbm = optionDbm(last?.rxPower);
  return [
    {
      key: 'lq',
      title: 'Link quality',
      unit: '%',
      readout: [
        { name: 'Ground', text: fmt(last?.lq, '%') },
        { name: 'Receiver', text: fmt(last?.rxLq, '%') },
        ...(last?.ant ? [{ name: 'Antenna 1', text: fmt(last.ant[0], '%') }, { name: 'Antenna 2', text: fmt(last.ant[1], '%') }] : []),
      ],
      series: [
        { name: 'Ground', values: stats.map((s) => s?.lq) },
        { name: 'Receiver', values: stats.map((s) => s?.rxLq) },
      ],
      floor: 0,
      ceil: 100,
      span: 20,
    },
    {
      key: 'valid',
      title: 'Valid frames',
      unit: '%',
      readout: [{ name: 'Ground', text: fmt(last?.lqValid, '%') }],
      series: [{ name: 'Ground', values: stats.map((s) => s?.lqValid) }],
      floor: 0,
      ceil: 100,
      span: 20,
    },
    {
      key: 'signal',
      title: 'Signal',
      unit: 'dBm',
      readout: [
        { name: 'Ground', text: fmt(ok(last?.rssi1), 'dBm') + (ok(last?.rssi2) !== undefined ? ` · ${last?.rssi2}` : '') },
        { name: 'Receiver', text: fmt(ok(last?.rxRssi), 'dBm') },
      ],
      series: [
        { name: 'Ground', values: stats.map((s) => ok(s?.rssi1)) },
        { name: 'Receiver', values: stats.map((s) => ok(s?.rxRssi)) },
      ],
      span: 20,
    },
    {
      key: 'snr',
      title: 'SNR',
      unit: 'dB',
      readout: [{ name: 'Ground', text: fmt(ok(last?.snr1), 'dB') }],
      series: [{ name: 'Ground', values: stats.map((s) => ok(s?.snr1)) }],
      span: 10,
    },
    {
      key: 'power',
      title: 'Transmit power',
      unit: 'dBm',
      readout: [
        { name: 'Ground', text: last?.txPower !== undefined ? `${last.txPower} dBm · ${mw(last.txPower)}` : '–' },
        {
          name: 'Receiver',
          text: last?.rxPower ? (rxDbm !== undefined ? `${rxDbm} dBm · ${last.rxPower}` : last.rxPower) : last ? 'not told' : '–',
        },
      ],
      series: [
        { name: 'Ground', values: stats.map((s) => s?.txPower) },
        { name: 'Receiver', values: stats.map((s) => optionDbm(s?.rxPower)) },
      ],
      span: 10,
    },
    {
      key: 'data',
      title: 'Data',
      unit: 'B/s',
      readout: [
        { name: 'Down', text: fmt(last?.bytesRx, 'B/s') },
        { name: 'Up', text: fmt(last?.bytesTx, 'B/s') },
      ],
      series: [
        { name: 'Down', values: stats.map((s) => s?.bytesRx) },
        { name: 'Up', values: stats.map((s) => s?.bytesTx) },
      ],
      floor: 0,
      span: 200,
    },
  ];
}

// the range a graph shows: the data, at least `span` wide, rounded to tidy steps, inside floor/ceil
export function metricRange(m: Metric): [number, number] {
  const all = m.series.flatMap((s) => s.values).filter((v): v is number => v !== undefined);
  if (!all.length) return [m.floor ?? 0, m.ceil ?? (m.floor ?? 0) + m.span];
  let lo = Infinity;
  let hi = -Infinity;
  for (const v of all) {
    // not Math.min(...all): a long session has more values than a call takes
    lo = Math.min(lo, v);
    hi = Math.max(hi, v);
  }
  if (hi - lo < m.span) {
    const mid = (hi + lo) / 2;
    lo = mid - m.span / 2;
    hi = mid + m.span / 2;
  }
  const step = m.span / 4;
  lo = Math.floor(lo / step) * step;
  hi = Math.ceil(hi / step) * step;
  if (m.floor !== undefined && lo < m.floor) [lo, hi] = [m.floor, Math.max(hi, m.floor + m.span)];
  if (m.ceil !== undefined && hi > m.ceil) [lo, hi] = [Math.min(lo, m.ceil - m.span), m.ceil];
  return [lo, hi];
}

// a polyline over the last minute, 2 points a second, newest at the right
// one line per run of samples, so a gap (no link, another page open) stays empty instead of bridged; a lone sample
// is a dot (the same point twice, with round caps)
export function polylines(values: (number | undefined)[], lo: number, hi: number, w: number, h: number): string[] {
  const step = w / 119;
  const x0 = w - (values.length - 1) * step;
  const runs: string[][] = [[]];
  values.forEach((v, i) => {
    if (v === undefined) {
      if (runs[runs.length - 1].length) runs.push([]);
      return;
    }
    runs[runs.length - 1].push(`${(x0 + i * step).toFixed(1)},${(h - ((Math.min(hi, Math.max(lo, v)) - lo) / (hi - lo)) * h).toFixed(1)}`);
  });
  return runs.filter((r) => r.length).map((r) => (r.length === 1 ? `${r[0]} ${r[0]}` : r.join(' ')));
}

// the stream starts again after another page: the last minute stays, the time without it becomes empty samples
export function resumeHistory(stats: History, stoppedAt: number, now: number): History {
  if (!stoppedAt) return stats;
  const missed = Math.round((now - stoppedAt) / 500);
  return missed >= 120 ? [] : [...stats, ...new Array<undefined>(missed).fill(undefined)].slice(-120);
}
