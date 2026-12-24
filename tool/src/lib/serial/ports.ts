// Which ports the user can pick: the desktop app lists them, the browser asks through its own chooser.
// A TetherLRS radio sits behind a plain USB serial adapter, so USB alone cannot tell it apart: ports where the tool
// once found a Tx or a receiver are remembered, the others are named after what their USB IDs say they are.

import { DemoSerialPort } from './demo-port';
import { listNativePorts, TauriSerialPort, type NativePortInfo } from './tauri-port';
import { forgetGonePassthroughs, passthroughUart } from './passthrough';

export type PortKind = 'tlrs' | 'tlrs-rx' | 'adapter' | 'esp' | 'other' | 'fc' | 'demo';

export interface KnownTx {
  txName: string;
  baud: number;
}

// a receiver on the adapter: its settings come through the ground radio, so the Device page only names it
export interface KnownRx {
  rx: true;
  name?: string; // its board, once the Firmware page read it
}

type Known = KnownTx | KnownRx;

export interface PortEntry {
  key: string; // stable across refreshes, also the memory key
  label: string; // COM17
  kind: PortKind;
  name: string; // what it is, e.g. "USB serial adapter (CP210x)"
  via: string; // how it is plugged in, the same even once a TetherLRS Tx was found on it
  detail: string; // product string and USB IDs
  nativeUsb: boolean; // the chip's own USB, which resets it into its bootloader, whatever was found on it
  known?: KnownTx;
  receiver?: KnownRx;
  passthrough?: number; // a flight controller forwarding to this UART of its own
  port: SerialPort;
}

export const isDesktop = typeof window !== 'undefined' && '__TAURI_INTERNALS__' in window;
export const hasWebSerial = typeof navigator !== 'undefined' && 'serial' in navigator;

const MEMORY = 'tetherlrs.knownPorts';
const ORDER: PortKind[] = ['tlrs', 'tlrs-rx', 'adapter', 'esp', 'other', 'fc', 'demo'];

const hex = (n?: number) => (n === undefined ? '' : n.toString(16).padStart(4, '0'));

function classify(vid?: number, pid?: number): { kind: PortKind; name: string } {
  const id = `${hex(vid)}:${hex(pid)}`;
  if (vid === 0x10c4) return { kind: 'adapter', name: 'USB serial adapter (CP210x)' };
  if (vid === 0x1a86) return { kind: 'adapter', name: id === '1a86:7523' ? 'USB serial adapter (CH340)' : 'USB serial adapter (CH9102)' };
  if (vid === 0x0403) return { kind: 'adapter', name: 'USB serial adapter (FTDI)' };
  if (vid === 0x067b) return { kind: 'adapter', name: 'USB serial adapter (PL2303)' };
  if (vid === 0x303a) return { kind: 'esp', name: 'ESP32 with native USB' };
  if (id === '0483:5740' || vid === 0x2e3c) return { kind: 'fc', name: 'Flight controller (USB VCP)' };
  if (vid === undefined) return { kind: 'other', name: 'Serial port' };
  return { kind: 'other', name: 'USB serial device' };
}

function loadMemory(): Record<string, Known> {
  try {
    return JSON.parse(localStorage.getItem(MEMORY) ?? '{}');
  } catch {
    return {};
  }
}

function saveMemory(memory: Record<string, Known>) {
  try {
    localStorage.setItem(MEMORY, JSON.stringify(memory));
  } catch {
    // private window or storage blocked: the tool just won't remember
  }
}

export function rememberTx(entry: PortEntry, txName: string, baud: number): void {
  if (entry.kind !== 'demo') saveMemory({ ...loadMemory(), [entry.key]: { txName, baud } });
}

export function rememberRx(entry: PortEntry, name?: string): void {
  if (entry.kind !== 'demo') saveMemory({ ...loadMemory(), [entry.key]: { rx: true, name } });
}

export function forget(entry: PortEntry): void {
  const memory = loadMemory();
  delete memory[entry.key];
  saveMemory(memory);
}

// ports the tool may ask on its own: never a flight controller itself or unknown devices; a radio behind a flight
// controller only while this app has its passthrough open
export const probeable = (entry: PortEntry) =>
  entry.kind === 'adapter' || entry.kind === 'esp' || entry.kind === 'tlrs' || entry.kind === 'tlrs-rx' || (entry.kind === 'fc' && entry.passthrough !== undefined);

function entry(key: string, label: string, vid: number | undefined, pid: number | undefined, product: string | undefined, port: SerialPort, memory: Record<string, Known>): PortEntry {
  const c = classify(vid, pid);
  // a flight controller forwards to a radio only until it is power cycled: what was found behind it counts only while
  // this app has the passthrough open, else the FC itself would be asked
  const passthrough = c.kind === 'fc' ? passthroughUart(key) : undefined;
  const known = c.kind === 'fc' && passthrough === undefined ? undefined : memory[key];
  const via = passthrough !== undefined ? `${c.name}, passthrough to UART${passthrough}` : c.name;
  const product_ = product?.replace(/\s*\(COM\d+\)\s*$/, ''); // Windows repeats the port name
  const detail = [product_, vid !== undefined ? `USB ${hex(vid)}:${hex(pid)}` : undefined].filter(Boolean).join(' · ');
  const nativeUsb = c.kind === 'esp';
  if (known && 'rx' in known) return { key, label, nativeUsb, kind: 'tlrs-rx', name: ['TetherLRS Rx', known.name].filter(Boolean).join(' · '), via, detail, receiver: known, passthrough, port };
  return known ? { key, label, nativeUsb, kind: 'tlrs', name: `TetherLRS Tx · ${known.txName}`, via, detail, known, passthrough, port } : { key, label, nativeUsb, ...c, via, detail, passthrough, port };
}

const demo = new DemoSerialPort();
const demoEntry: PortEntry = { key: 'demo', nativeUsb: false, label: 'Demo Tx', kind: 'demo', name: '', via: '', detail: 'No hardware: answers like a TetherLRS Tx, to try the tool', port: demo as unknown as SerialPort };

const sorted = (list: PortEntry[]) => list.sort((a, b) => ORDER.indexOf(a.kind) - ORDER.indexOf(b.kind) || a.label.localeCompare(b.label, undefined, { numeric: true }));

// calls back when a port comes or goes (a radio plugged in or pulled out); returns the stop function
export function watchPorts(changed: () => void): () => void {
  if (!isDesktop) {
    if (!hasWebSerial) return () => {};
    navigator.serial.addEventListener('connect', changed);
    navigator.serial.addEventListener('disconnect', changed);
    return () => {
      navigator.serial.removeEventListener('connect', changed);
      navigator.serial.removeEventListener('disconnect', changed);
    };
  }
  let last: string | undefined;
  let stopped = false;
  const look = async () => {
    const now = (await listNativePorts().catch(() => [])).map((p) => `${p.path}|${p.vid}:${p.pid}|${p.serial ?? ''}`).sort().join(',');
    if (!stopped && last !== undefined && now !== last) changed();
    last = now;
  };
  void look();
  const timer = setInterval(() => void look(), 1500);
  return () => {
    stopped = true;
    clearInterval(timer);
  };
}

export async function listPorts(): Promise<PortEntry[]> {
  const memory = loadMemory();
  if (isDesktop) {
    const native: NativePortInfo[] = await listNativePorts();
    const keyOf = (p: NativePortInfo) => `${p.path}|${hex(p.vid)}:${hex(p.pid)}|${p.serial ?? ''}`;
    forgetGonePassthroughs(new Set(native.map(keyOf)));
    const list = native.map((p) => entry(keyOf(p), p.path, p.vid ?? undefined, p.pid ?? undefined, p.product ?? p.manufacturer ?? undefined, new TauriSerialPort(p) as unknown as SerialPort, memory));
    return [...sorted(list), demoEntry];
  }
  const granted = hasWebSerial ? await navigator.serial.getPorts() : [];
  const list = granted.map((port, i) => {
    const info = port.getInfo();
    return entry(`web|${hex(info.usbVendorId)}:${hex(info.usbProductId)}|${i}`, `Port ${i + 1}`, info.usbVendorId, info.usbProductId, undefined, port, memory);
  });
  return [...sorted(list), demoEntry];
}

// browser only: the browser's own chooser, which grants the page access to one more port
export async function requestPort(): Promise<SerialPort | undefined> {
  if (!hasWebSerial) return undefined;
  try {
    return await navigator.serial.requestPort();
  } catch {
    return undefined; // the user closed the chooser
  }
}
