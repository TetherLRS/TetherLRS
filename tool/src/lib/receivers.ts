// The receivers of one ground radio, as the pages show them. Boards of one kind all tell the same name, so each is called
// after its reply slot, which it keeps, or as the user calls it.

import type { LinkStats, RxInfo } from './device/cli-parse';

export interface Receiver {
  slot: number;
  title: string;
  board?: string;
  version?: string;
  connected: boolean;
  selected: boolean; // the parameters and the stats are of this one
  lq?: number; // as the ground radio hears it
  rssi?: number;
}

export type RxNames = Record<number, string>;

// what the stats line says is newer than the list
export function receiversOf(count: number, list: RxInfo[], last: LinkStats | undefined, names: RxNames): Receiver[] {
  if (count < 2) return [];
  return Array.from({ length: count }, (_, slot) => {
    const info = list.find((r) => r.slot === slot);
    const live = last?.mp?.find((m) => m.slot === slot);
    return {
      slot,
      title: names[slot] || `Receiver ${slot}`,
      board: info?.name,
      version: info?.version,
      connected: live ? live.lq !== undefined : (info?.connected ?? false),
      selected: live?.selected ?? info?.selected ?? slot === 0,
      lq: live ? live.lq : info?.lq,
      rssi: live ? live.rssi : info?.rssi,
    };
  });
}

// one came up after the list was read: its board is not known yet
export const newcomer = (list: RxInfo[], last: LinkStats | undefined) =>
  !!last?.mp?.some((m) => m.lq !== undefined && !list.find((r) => r.slot === m.slot)?.name);

//-- The names stay with this computer: under the ground radio and its port

const NAMES = 'tetherlrs.receiverNames';

function all(): Record<string, RxNames> {
  try {
    return JSON.parse(localStorage.getItem(NAMES) ?? '{}');
  } catch {
    return {};
  }
}

export const loadNames = (radio: string): RxNames => all()[radio] ?? {};

export function saveNames(radio: string, names: RxNames): void {
  try {
    localStorage.setItem(NAMES, JSON.stringify({ ...all(), [radio]: names }));
  } catch {
    // storage blocked: the names last until the app closes
  }
}
