// The ground radio and its receivers onto a new firmware in one go. Two versions may not hear each other, so nothing
// restarts until every receiver has the new one, whole and checked. Then they start it, and the ground radio gets it by
// cable. A receiver that hears no ground radio runs the new firmware and the one before in turn (src/rx/rx_update.h), so
// the two find each other whatever happens to the cable part.

import { app } from '$lib/app.svelte';
import { pace, updateReceiver, type RxUpdateOptions, type RxUpdateResult } from '$lib/device/rx-update';
import { note } from '$lib/journal';
import type { DemoSerialPort } from '$lib/serial/demo-port';
import { listPorts } from '$lib/serial/ports';
import { chooseEnv, keepsSettings, loadImage, type FirmwareInfo } from './manifest';
import { radios } from './radios.svelte';

export interface PairRow {
  slot?: number; // of a receiver; none: the ground radio
  title: string;
  board: string;
  runs?: string;
  info?: FirmwareInfo; // what it gets
  why?: string; // it cannot
  state?: 'waits' | 'sending' | 'has it' | 'starts' | 'writing' | 'done' | 'failed';
  part?: number; // of the sending, 0 to 1
  leftS?: number;
}

const sleep = (ms: number) => new Promise<void>((r) => setTimeout(r, ms));
const COMES_BACK_MS = 20000; // from the first restart, on the ground radio that still runs the one before, when that hears it
const LAST_BACK_MS = 12000; // and at least so much from the last one: after a minute the first ones try the firmware they had
const FINDS_MS = 150000; // the new firmware, the one before, and the new one again

class Pair {
  running = $state(false);
  stopping = $state(false);
  canStop = $state(false); // nothing has restarted yet
  private now = $state<PairRow[]>([]); // while it runs, and how it ended
  error = $state('');
  done = $state('');

  private plan = $derived.by((): PairRow[] => {
    const v = app.version;
    if (!v || v.onlyRx) return [];
    const row = (role: 'Tx' | 'Rx', title: string, board: string, runs?: string, slot?: number): PairRow => {
      const env = app.manifest && chooseEnv(app.manifest, role, 'TetherLRS', board);
      const info = env ? app.manifest?.[env] : undefined;
      const why = !app.manifest
        ? undefined
        : !info
          ? 'The firmware list has no build for it'
          : role === 'Rx' && !info.chip.startsWith('esp32')
            ? 'It has no room for a second firmware: by cable, or through its autopilot'
            : !keepsSettings(runs, info.version)
              ? `${info.version} does not take over its settings: by cable, with the bind phrase`
              : undefined;
      return { slot, title, board, runs, info, why };
    };
    const rx = app.receivers.length
      ? app.receivers.filter((r) => r.connected).map((r) => row('Rx', r.title, r.board ?? '', r.version, r.slot))
      : v.rxName
        ? [row('Rx', 'Receiver', v.rxName, v.rxVersion, 0)]
        : [];
    return [...rx, row('Tx', 'Ground radio', v.txName.replace(/ TX$/i, ''), v.txVersion)];
  });

  get rows(): PairRow[] {
    return this.now.length ? this.now : this.plan;
  }

  // the receivers that would be left behind
  away = $derived(app.receivers.filter((r) => !r.connected).map((r) => r.title));

  private async each(r: PairRow, image: Uint8Array, several: boolean, opts: RxUpdateOptions): Promise<RxUpdateResult> {
    const left = pace();
    return app.talk(async (link, tx) => {
      if (several && !(await tx.pickRx(r.slot!))) return { ok: false, message: 'it does not answer' };
      return updateReceiver(
        link,
        image,
        (step, sent, total) => {
          if (step === 'sending') Object.assign(r, { part: sent / total, leftS: left(step, sent, total) });
        },
        () => this.stopping,
        opts,
      );
    });
  }

  // those that have the link again and run it: false when the time is over
  private async wait(rows: PairRow[], images: Map<string, Uint8Array>, several: boolean, ms: number): Promise<boolean> {
    const missing = new Set(rows);
    for (const end = performance.now() + ms; missing.size && performance.now() < end; ) {
      const list = several ? await app.talk((_, tx) => tx.rxList()) : [];
      for (const r of [...missing]) {
        const up = several ? list.find((x) => x.slot === r.slot)?.name : await app.talk(async (_, tx) => (await tx.version())?.rxConnected);
        if (!up) continue;
        const runs = await this.each(r, images.get(r.info!.env)!, several, { look: true });
        if (runs.message === 'already') {
          Object.assign(r, { state: 'done', runs: r.info!.version });
          missing.delete(r);
        } else if (runs.message === 'it runs another firmware') {
          throw this.at(r, 'it is back with the firmware it had: the new one does not start there, or did not find the ground radio');
        }
      }
      await sleep(500);
    }
    return !missing.size;
  }

  private at(r: PairRow, message: string): Error {
    r.state = 'failed';
    return new Error(`${r.title}: ${message}`);
  }

  async start(): Promise<void> {
    if (this.running || app.state !== 'connected') return;
    this.now = this.plan.map((r) => ({ ...r, state: 'waits' }));
    const rows = this.now; // the state's own objects
    const ground = rows[rows.length - 1];
    const rx = rows.slice(0, -1);
    const several = app.receivers.length > 0;
    const port = app.port;
    if (!port || !rx.length || rows.some((r) => !r.info || r.why)) return void (this.now = []);
    Object.assign(this, { running: true, stopping: false, canStop: true, error: '', done: '' });
    let after = 'Nothing has changed: all of them run what they ran.';
    note(`${rows.length} radios to ${ground.info!.version}`);
    try {
      const images = new Map<string, Uint8Array>();
      for (const r of rows) if (!images.has(r.info!.env)) images.set(r.info!.env, await loadImage(app.firmwareBase, r.info!, false));

      const go: PairRow[] = [];
      for (const r of rx) {
        r.state = 'sending';
        const got = await this.each(r, images.get(r.info!.env)!, several, { hold: true });
        if (!got.ok) throw this.at(r, got.message ?? 'not sent');
        r.state = got.message === 'already' ? 'done' : 'has it';
        if (r.state === 'has it') go.push(r);
      }

      this.canStop = false;
      after = 'The receivers find the ground radio again by themselves: leave them powered.';
      const restarted = performance.now();
      for (const r of go) {
        r.state = 'starts';
        const got = await this.each(r, images.get(r.info!.env)!, several, { waitMs: 0 });
        if (!got.ok) throw this.at(r, got.message ?? 'not started');
      }
      // one that does not start there tells it before the ground radio changes; versions that do not hear each other wait
      await this.wait(go, images, several, Math.max(LAST_BACK_MS, COMES_BACK_MS - (performance.now() - restarted)));

      ground.state = 'writing';
      try {
        if (port.kind === 'demo') {
          await app.disconnect();
          await (port.port as unknown as DemoSerialPort).update(ground.info!.version, (part) => (radios.progress = part));
        } else {
          await radios.updateGround(ground.info!, images.get(ground.info!.env)!);
        }
      } catch (e) {
        throw this.at(ground, e instanceof Error ? e.message : String(e));
      }
      for (const end = performance.now() + 30000; !app.version && performance.now() < end; await sleep(1000)) {
        const entry = port.kind === 'demo' ? port : (await listPorts()).find((p) => p.key === port.key);
        if (entry) await app.connect(entry);
      }
      if (!app.version) throw this.at(ground, 'it has the new firmware and does not answer: power it off and on, then Connect on the Device page');
      Object.assign(ground, { state: 'done', runs: app.version.txVersion });

      for (const r of go) r.state = 'starts';
      if (!(await this.wait(go, images, several, FINDS_MS))) {
        const lost = go.filter((r) => r.state !== 'done');
        throw this.at(lost[0], 'it has not come back yet. Leave it powered: it tries the new firmware and the one before in turn, a minute each');
      }
      await app.talk(() => app.refresh());
      this.done = `${rows.length === 2 ? 'Both run' : `All ${rows.length} run`} ${ground.info!.version} now, and are connected.`;
      note(this.done);
    } catch (e) {
      const why = e instanceof Error ? e.message : String(e);
      this.error = this.stopping ? `Stopped. ${after}` : `${why.replace(/\.$/, '')}. ${after}`;
      note(this.error);
    } finally {
      Object.assign(this, { running: false, stopping: false, canStop: false });
    }
  }

  stop(): void {
    this.stopping = true;
  }

  // the page as it was before, with what the radios run now
  clear(): void {
    if (!this.running) Object.assign(this, { now: [], error: '', done: '' });
  }
}

export const pair = new Pair();
