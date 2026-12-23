// Where an update goes, so that the radio has a whole firmware at any moment of it.
//
// ESP32 family: two application slots. The update goes into the one that does not run, and only then a record of 32
// bytes in "otadata" makes the boot loader take it; marked new, it falls back to the old one unless the new firmware
// says it runs (firmware/src/common/safe_start.h). ESP8266: room for one, so the update waits in free flash and the
// boot loader (Arduino's eboot) copies it over at the restart, on a command left in the memory that survives it.

import type { Read } from './detect';

export interface Slots {
  apps: { at: number; size: number }[];
  running: number; // index into apps
  otadata: number; // its address
  seq: number; // of the record in charge, 0: none
  record: number; // which of the two sectors holds it, -1: none
}

const SECTOR = 0x1000;
const BAD_STATES = [3, 4]; // ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED

// as the boot loader checks a record: CRC-32 of the sequence number, started at 0
export function seqCrc(seq: number): number {
  let crc = 0;
  for (let i = 0; i < 4; i++) {
    crc ^= (seq >>> (8 * i)) & 0xff;
    for (let b = 0; b < 8; b++) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
  }
  return ~crc >>> 0;
}

// undefined: no partition table, or not two slots
export async function readSlots(read: Read): Promise<Slots | undefined> {
  const table = await read(0x8000, 0xc00);
  const v = new DataView(table.buffer, table.byteOffset, table.length);
  const apps: Slots['apps'] = [];
  let otadata = 0;
  for (let o = 0; o + 32 <= table.length && v.getUint16(o, true) === 0x50aa; o += 32) {
    const [type, subtype] = [table[o + 2], table[o + 3]];
    if (type === 0 && subtype >= 0x10 && subtype < 0x20) apps[subtype - 0x10] = { at: v.getUint32(o + 4, true), size: v.getUint32(o + 8, true) };
    if (type === 1 && subtype === 0) otadata = v.getUint32(o + 4, true);
  }
  if (!otadata || apps.length !== 2 || !apps[0] || !apps[1]) return undefined;

  let seq = 0;
  let record = -1;
  for (let i = 0; i < 2; i++) {
    const r = await read(otadata + i * SECTOR, 32);
    const e = new DataView(r.buffer, r.byteOffset, 32);
    const s = e.getUint32(0, true);
    if (s === 0 || s === 0xffffffff || e.getUint32(28, true) !== seqCrc(s) || BAD_STATES.includes(e.getUint32(24, true))) continue;
    if (s > seq) [seq, record] = [s, i];
  }
  let running = seq ? (seq - 1) % 2 : 0;
  // the boot loader takes the other slot when there is no application in the one it should start
  if ((await read(apps[running].at, 4))[0] !== 0xe9 && (await read(apps[1 - running].at, 4))[0] === 0xe9) running = 1 - running;
  return { apps, running, otadata, seq, record };
}

// the record that puts the slot not running in charge, and where it goes: never over the one in charge now
export function switchRecord(s: Slots): { at: number; data: Uint8Array } {
  const target = 1 - s.running;
  let seq = s.seq + 1;
  while ((seq - 1) % 2 !== target) seq++;
  const data = new Uint8Array(SECTOR).fill(0xff);
  const v = new DataView(data.buffer);
  v.setUint32(0, seq, true);
  v.setUint32(24, 0, true); // ESP_OTA_IMG_NEW
  v.setUint32(28, seqCrc(seq), true);
  return { at: s.otadata + (s.record === 0 ? SECTOR : 0), data };
}

// ESP8266: the free flash between the application and the settings (setup_storage.h keeps two sectors at 0xFA000)
export const STAGE_AT = 0x80000;
export const STAGE_SIZE = 0xfa000 - STAGE_AT;
export const EBOOT_COMMAND_AT = 0x60001200;

// eboot's struct eboot_command: magic, action 1 = copy, from, to, size, and its CRC over all before it
export function copyCommand(from: number, to: number, size: number): Uint32Array {
  const words = new Uint32Array(32);
  words.set([0xeb001000, 1, from, to, size]);
  let crc = 0xffffffff;
  for (const byte of new Uint8Array(words.buffer, 0, 31 * 4)) {
    for (let bit = 0x80; bit; bit >>= 1) {
      const top = (crc & 0x80000000) !== 0;
      crc = (crc << 1) ^ (top !== ((byte & bit) !== 0) ? 0x04c11db7 : 0);
    }
  }
  words[31] = crc >>> 0;
  return words;
}

// whole flash sectors, the rest as erased
export function padToSector(image: Uint8Array): Uint8Array {
  const out = new Uint8Array(Math.ceil(image.length / SECTOR) * SECTOR).fill(0xff);
  out.set(image);
  return out;
}
