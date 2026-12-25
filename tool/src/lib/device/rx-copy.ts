// The settings of one receiver on the others of the same ground radio. Which value is meant goes by its text: another
// board may have other powers, in other places of its list.

import { optionArg, type Param } from './cli-parse';
import type { TxSession } from './tx';

// what is each one's own stays: its antennas, its MAVLink system ID, its reply slot
export const COPIED = ['Rx Power', 'Rx Ser Port', 'Rx Ser Baudrate', 'Rx Ser Link Mode', 'Rx Snd RadioStat', 'Rx Mav Coalesce', 'Rx Mav Round'];

export interface CopyResult {
  slot: number;
  silent?: boolean; // it did not answer
  kept: string[]; // the parameters that are still its own
}

export async function copyToReceivers(
  tx: TxSession,
  params: Param[],
  from: number,
  to: number[],
  onStep: (slot: number, checking: boolean) => void,
): Promise<CopyResult[]> {
  const wanted = params.filter((p) => COPIED.includes(p.name) && !p.unavailable);
  const differ = (theirs: Param[]) => wanted.filter((w) => theirs.find((p) => p.name === w.name)?.text !== w.text);
  let last = from; // the one the ground radio shows
  try {
    for (const slot of to) {
      onStep(slot, false);
      if (!(await tx.pickRx(slot))) continue;
      last = slot;
      for (const w of differ(await tx.params('rx'))) {
        const { list } = await tx.options(w.name);
        const same = list?.find((o) => o.text === w.text);
        if (same) await tx.setParam(w.name, optionArg(list, same.index));
      }
    }
    // read again from each: the ground radio shows what it sent until it has picked another one
    if (last === to[0]) await tx.pickRx(from);
    const results: CopyResult[] = [];
    for (const slot of to) {
      onStep(slot, true);
      const there = await tx.pickRx(slot);
      results.push({ slot, silent: !there || undefined, kept: there ? differ(await tx.params('rx')).map((p) => p.name) : [] });
    }
    return results;
  } finally {
    await tx.pickRx(from);
  }
}
