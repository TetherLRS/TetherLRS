import { describe, expect, it } from 'vitest';
import type { Param } from './cli-parse';
import { copyToReceivers } from './rx-copy';
import type { TxSession } from './tx';

// a ground radio that shows the settings of the receiver it picked last; a pick of the same one changes nothing there
function ground(silent: number[] = []) {
  const theirs = [0, 1, 2, 3].map((slot) => (slot === 0 ? '115200' : '57600'));
  const picks: number[] = [];
  let shown = 0;
  let stale: string | undefined; // what was sent, shown until another one is picked
  const tx = {
    pickRx: async (slot: number) => {
      picks.push(slot);
      if (silent.includes(slot)) return false;
      if (slot !== shown) stale = undefined;
      shown = slot;
      return true;
    },
    params: async () => [{ name: 'Rx Ser Baudrate', text: stale ?? theirs[shown] }],
    options: async () => ({ list: [{ index: 0, text: '57600' }, { index: 1, text: '115200' }] }),
    setParam: async () => ((stale = '115200'), (theirs[shown] = shown === 3 ? '57600' : '115200'), { ok: true }), // the last one does not take it
  };
  return { tx: tx as unknown as TxSession, picks };
}
const wanted = [{ name: 'Rx Ser Baudrate', text: '115200' }] as Param[];

describe('the settings of one receiver on the others', () => {
  it('are read again from each, and it picks no more often than it has to', async () => {
    const { tx, picks } = ground();
    expect(await copyToReceivers(tx, wanted, 0, [1, 2, 3], () => {})).toEqual([
      { slot: 1, silent: undefined, kept: [] }, { slot: 2, silent: undefined, kept: [] }, { slot: 3, silent: undefined, kept: ['Rx Ser Baudrate'] },
    ]);
    expect(picks).toEqual([1, 2, 3, 1, 2, 3, 0]);
  });

  it('a single other one: another is picked in between, or it would show what was sent', async () => {
    const { tx, picks } = ground();
    expect(await copyToReceivers(tx, wanted, 0, [3], () => {})).toEqual([{ slot: 3, silent: undefined, kept: ['Rx Ser Baudrate'] }]);
    expect(picks).toEqual([3, 0, 3, 0]);
  });

  it('one that does not answer', async () => {
    const { tx } = ground([2]);
    expect(await copyToReceivers(tx, wanted, 0, [1, 2], () => {})).toEqual([{ slot: 1, silent: undefined, kept: [] }, { slot: 2, silent: true, kept: [] }]);
  });
});
