// The pretend ground radio's link history: three sessions, the last one goes on.

const COLUMNS = 's,rssi_ground,rssi_receiver,lq_ground,lq_receiver,snr_ground,power_dbm,mode,band,bytes_up,bytes_down,fresh,gap_ms,receivers';
const LENGTHS = [412, 1460, 65];
const START = performance.now();

function seconds(session: number): number {
  const s = LENGTHS[session - 1];
  return session === LENGTHS.length ? s + Math.floor((performance.now() - START) / 1000) : s;
}

// out and back, with a turn behind something on the way
function lines(session: number): string[] {
  const n = seconds(session);
  const out = ['# 0.0 s: link up, Long, 868M'];
  let rng = session * 7919;
  const noise = () => ((rng = (rng * 48271) % 2147483647) / 2147483647) * 2 - 1;
  const lostAt = session === 2 ? 905 : -1;
  for (let s = 0; s < n + (session === LENGTHS.length ? 0 : 60); s++) {
    if (s === n) out.push(`# ${n}.0 s: link lost, last heard at -61 dBm`);
    if (s === lostAt) out.push(`# ${s}.0 s: link lost, last heard at -112 dBm`);
    if (s === lostAt + 7 && lostAt > 0) out.push(`# ${s}.0 s: link up, Long, 868M`);
    if (s >= n || (lostAt > 0 && s >= lostAt && s < lostAt + 7)) {
      out.push(`${s},,,0,0,,27,Long,868M,0,0,50,2550,0`);
      continue;
    }
    const far = Math.sin((Math.PI * s) / Math.max(n, 300)) * (session === 2 ? 1 : 0.6);
    const behind = session === 2 ? Math.max(0, 1 - Math.abs(s - 905) / 25) : 0;
    const rssi = Math.round(-58 - 40 * far - 14 * behind + 3 * noise());
    const lq = Math.max(20, Math.round(100 - 60 * behind - 4 * far * Math.abs(noise())));
    const dbm = Math.min(27, Math.round(14 + 18 * far));
    out.push([s, rssi, rssi - 3, lq, Math.max(20, lq - Math.round(3 * Math.abs(noise()))), Math.round(9 - 12 * far), dbm, 'Long', '868M',
      64, Math.round((640 + 60 * noise()) / 32) * 32, lq > 95 ? 99 : lq - 5, lq > 95 ? 0 : 53 * Math.round((100 - lq) / 8), 1].join(','));
  }
  return out;
}

export function demoHistory(): string[] {
  return LENGTHS.map((_, i) => {
    const rows = lines(i + 1).filter((l) => l[0] !== '#').map((l) => l.split(',')).filter((f) => f[13] === '1').slice(2, -2);
    const least = (k: number) => Math.min(...rows.map((f) => +f[k]));
    return `  ${i + 1}: ${seconds(i + 1)} s, at worst LQ ${Math.min(least(3), least(4))} %, RSSI ${Math.min(least(1), least(2))} dBm, ${Math.max(...rows.map((f) => +f[12]))} ms without a frame, link lost ${i === 1 ? '1 time' : '0 times'}${i === LENGTHS.length - 1 ? ', now' : ''}`;
  });
}

export function demoSession(session: number, radio: string): string[] {
  if (!LENGTHS[session - 1]) return ['err: no such session'];
  const l = lines(session);
  return [`  session ${session}, ${radio}, v2.0.00`, COLUMNS, ...l, `  end, ${l.length} lines`];
}
