import { describe, expect, it } from 'vitest';
import { copyCommand, padToSector, readSlots, seqCrc, STAGE_AT, STAGE_SIZE, switchRecord } from './boot-slots';

// a flash of 4 MB with a partition table as gen_esp32part.py writes it
const TLRS = [[1, 2, 0x9000, 0x5000], [1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0x140000], [0, 0x11, 0x150000, 0x140000]];
const ELRS = [[1, 2, 0x9000, 0x5000], [1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0x1e0000], [0, 0x11, 0x1f0000, 0x1e0000]];

function flash(table: number[][], records: ([number, number] | undefined)[] = [], apps = [0x10000]): Uint8Array {
  const f = new Uint8Array(0x400000).fill(0xff);
  const v = new DataView(f.buffer);
  table.forEach(([type, sub, at, size], i) => {
    const o = 0x8000 + i * 32;
    v.setUint16(o, 0x50aa, true);
    f[o + 2] = type;
    f[o + 3] = sub;
    v.setUint32(o + 4, at, true);
    v.setUint32(o + 8, size, true);
  });
  records.forEach((r, i) => r && write(f, 0xe000 + i * 0x1000, record(...r)));
  for (const a of apps) f[a] = 0xe9;
  return f;
}
function record(seq: number, state: number, crc = seqCrc(seq)): Uint8Array {
  const d = new Uint8Array(0x1000).fill(0xff);
  const v = new DataView(d.buffer);
  v.setUint32(0, seq, true);
  v.setUint32(24, state, true);
  v.setUint32(28, crc, true);
  return d;
}
const write = (f: Uint8Array, at: number, d: Uint8Array) => f.set(d, at);
const reader = (f: Uint8Array) => async (at: number, size: number) => f.slice(at, at + size);

// bootloader_utility_get_selected_boot_partition() of ESP-IDF 4.4.7 with rollback, what the chip does at a start
function boot(f: Uint8Array): number {
  const v = new DataView(f.buffer);
  const at = [0xe000, 0xf000];
  for (const a of at) if (v.getUint32(a + 24, true) === 1) v.setUint32(a + 24, 4, true);
  const good = at.filter((a) => v.getUint32(a, true) !== 0xffffffff && ![3, 4].includes(v.getUint32(a + 24, true)) && v.getUint32(a + 28, true) === seqCrc(v.getUint32(a, true)));
  if (!good.length) return 0;
  const a = good.sort((x, y) => v.getUint32(y, true) - v.getUint32(x, true))[0];
  if (v.getUint32(a + 24, true) === 0) v.setUint32(a + 24, 1, true);
  return (v.getUint32(a, true) - 1) % 2;
}
const markValid = (f: Uint8Array) => {
  const v = new DataView(f.buffer);
  for (const a of [0xe000, 0xf000]) if (v.getUint32(a + 24, true) === 1) v.setUint32(a + 24, 2, true);
};

describe('the two slots of an ESP32', () => {
  it('has the CRC of the boot_app0.bin every image starts with', () => {
    expect(seqCrc(1)).toBe(0x4743989a);
  });

  it('knows which one runs', async () => {
    const run = async (f: Uint8Array) => (await readSlots(reader(f)))?.running;
    expect(await run(flash(TLRS))).toBe(0); // nothing recorded yet
    expect(await run(flash(TLRS, [[1, 0xffffffff]]))).toBe(0);
    expect(await run(flash(TLRS, [[1, 0xffffffff], [2, 2]], [0x10000, 0x150000]))).toBe(1);
    expect(await run(flash(TLRS, [[3, 2], [2, 2]], [0x10000, 0x150000]))).toBe(0);
    expect(await run(flash(TLRS, [[1, 2], [2, 4]], [0x10000, 0x150000]))).toBe(0); // the update that did not start
    expect(await run(flash(TLRS, [[1, 2], [2, 2]]))).toBe(0); // no application in the slot in charge
  });

  it('takes the addresses from the table on the radio, ExpressLRS has its own', async () => {
    const s = await readSlots(reader(flash(ELRS, [[1, 2], [2, 2]], [0x10000, 0x1f0000])));
    expect(s?.apps[s.running].at).toBe(0x1f0000);
  });

  it('is undefined without two slots', async () => {
    expect(await readSlots(reader(new Uint8Array(0x400000).fill(0xff)))).toBeUndefined();
    expect(await readSlots(reader(flash(TLRS.slice(0, 3))))).toBeUndefined();
  });

  it('starts the update, and stays with it once it says it runs', async () => {
    const f = flash(TLRS, [[1, 0xffffffff]]);
    let runs = 0;
    for (let n = 0; n < 5; n++) {
      const s = (await readSlots(reader(f)))!;
      expect(s.running).toBe(runs);
      f[s.apps[1 - s.running].at] = 0xe9;
      const r = switchRecord(s);
      write(f, r.at, r.data);
      runs = 1 - runs;
      expect(boot(f)).toBe(runs);
      markValid(f);
      expect(boot(f)).toBe(runs);
    }
  });

  it('goes back when the update never says so, and the next update still works', async () => {
    for (const first of [undefined, [1, 0xffffffff], [5, 2]] as ([number, number] | undefined)[]) {
      const f = flash(TLRS, [first], [0x10000, 0x150000]);
      let r = switchRecord((await readSlots(reader(f)))!);
      write(f, r.at, r.data);
      expect(boot(f)).toBe(1); // tried once
      expect(boot(f)).toBe(0); // and back
      expect(boot(f)).toBe(0);
      const s = (await readSlots(reader(f)))!;
      expect(s.running).toBe(0);
      r = switchRecord(s);
      write(f, r.at, r.data);
      expect(boot(f)).toBe(1);
      markValid(f);
      expect(boot(f)).toBe(1);
    }
  });

  it('keeps the old one when the power goes while the record is written', async () => {
    const f = flash(TLRS, [[4, 2], [3, 2]], [0x10000, 0x150000]);
    expect(boot(f)).toBe(1);
    const r = switchRecord((await readSlots(reader(f)))!);
    expect(r.at).toBe(0xf000); // not the sector in charge
    for (let n = 0; n < 32; n++) {
      const g = f.slice();
      write(g, r.at, new Uint8Array(0x1000).fill(0xff)); // erased
      write(g, r.at, r.data.subarray(0, n));
      expect(boot(g)).toBe(1);
    }
  });
});

describe('the copy at the restart of an ESP8266', () => {
  it('is the command eboot reads', () => {
    const w = copyCommand(STAGE_AT, 0, 0x58000);
    expect([...w.slice(0, 5)]).toEqual([0xeb001000, 1, 0x80000, 0, 0x58000]);
    expect(w.length).toBe(32);
    // eboot_command.c, the CRC run over the command and its own CRC, most significant byte first, leaves nothing
    let crc = 0xffffffff;
    const bytes = [...new Uint8Array(w.buffer, 0, 124), w[31] >>> 24, (w[31] >>> 16) & 0xff, (w[31] >>> 8) & 0xff, w[31] & 0xff];
    for (const c of bytes) for (let i = 0x80; i; i >>= 1) crc = ((crc << 1) ^ ((crc >>> 31) !== (c & i ? 1 : 0) ? 0x04c11db7 : 0)) >>> 0;
    expect(crc).toBe(0);
  });

  it('waits between the application and the settings', () => {
    expect(STAGE_AT + STAGE_SIZE).toBe(0xfa000);
    expect(padToSector(new Uint8Array(0x1001)).length).toBe(0x2000);
    expect(padToSector(new Uint8Array(0x1000)).length).toBe(0x1000);
  });
});
