// The tool's state and what the pages ask of the device. One connection at a time.

import { DeviceLink, sleep } from './device/link';
import { FAST_BAUDS, TX_BAUDS, TxSession } from './device/tx';
import { RX_BAUDS, RxSession } from './device/rx';
import type { LinkStats, CustomPlan, DeviceVersion, Param, ParamOptions, RxInfo } from './device/cli-parse';
import { runLoopback, type BenchmarkOptions, type BenchmarkProgress, type BenchmarkResult } from './device/benchmark';
import type { Session, SessionRecord } from './device/history';
import { addPass, type LinkChannel, type ScanBand } from './device/scan';
import { copyToReceivers, type CopyResult } from './device/rx-copy';
import { pace, updateReceiver, type RxUpdateResult, type RxUpdateStep } from './device/rx-update';
import { resumeHistory, type History } from './link-metrics';
import { loadNames, newcomer, receiversOf, saveNames, type RxNames } from './receivers';
import { isDesktop, rememberRx, rememberTx, type PortEntry } from './serial/ports';
import { loadImage, loadManifest, type FirmwareInfo, type Manifest } from './firmware/manifest';
import { journal, note } from './journal';
import { buildReport, systemOf, type ReportParts } from './report';
import { isNewer, major } from './versions';
import { version as TOOL_VERSION } from '../../package.json';

export type Page = 'device' | 'params' | 'link' | 'test' | 'history' | 'terminal' | 'firmware';
// the pages that show the link live: between them the stats stream goes on, so the graphs keep their minute
export const statsPage = (p: Page) => p === 'device' || p === 'link' || p === 'test';
export type ConnState = 'idle' | 'connecting' | 'connected' | 'busy';

// the web app on GitHub Pages has the firmware next to it; the desktop app and a local dev server fetch it from there, a
// release candidate its own: another version does not talk to it over the air
const SITE = 'https://tetherlrs.github.io/TetherLRS/';
const CANDIDATE = TOOL_VERSION.includes('-') ? 'rc/' : '';
const PAGES_FIRMWARE = `${SITE}${CANDIDATE}firmware/latest/`;
export const DEFAULT_FIRMWARE_BASE =
  typeof location !== 'undefined' && location.protocol === 'https:' && /(^|\.)github\.io$/.test(location.hostname)
    ? new URL('firmware/latest/', location.href).href
    : PAGES_FIRMWARE;

// another source (a local build, a fork's site) is remembered once a list has loaded from it
const SOURCE = 'tetherlrs.firmwareSource';
const BIND_WATCH_S = 180; // how long the tool waits for the Tx to restart after a bind

function savedSource(): string {
  try {
    return localStorage.getItem(SOURCE) || DEFAULT_FIRMWARE_BASE;
  } catch {
    return DEFAULT_FIRMWARE_BASE;
  }
}

function saveSource(base: string): void {
  try {
    if (base === DEFAULT_FIRMWARE_BASE) localStorage.removeItem(SOURCE);
    else localStorage.setItem(SOURCE, base);
  } catch {
    // storage blocked: the default comes back next time
  }
}

// a new firmware for the receiver over the link
interface RxUpdate {
  running: boolean;
  stopping?: boolean;
  step: RxUpdateStep;
  sent: number;
  total: number;
  leftS?: number;
  done?: string;
  error?: string;
}

// the ground radio's link history
interface Recorded {
  list: Session[]; // the newest first
  why?: string; // there is none
  asked?: boolean;
  loading?: number; // the session that is coming, and how many of its lines have
  lines?: number;
  records: Record<number, SessionRecord>; // those that came
  failed?: number;
}

class App {
  page = $state<Page>('device');
  state = $state<ConnState>('idle');
  private statusNow = $state('');
  private errorNow = $state('');
  portKey = $state('');
  baud = $state(0); // 0 = try them all
  version = $state<DeviceVersion | undefined>();
  params = $state<Param[]>([]);
  options = $state<Record<string, ParamOptions>>({});
  unsaved = $state(false);
  stats = $state<History>([]);
  streaming = $state(false);
  binding = $state(false); // the Tx is binding a receiver: no stats stream, the CLI is waited on
  linkMetric = $state('lq'); // the measure the Link page shows large
  advancedOpen = $state(false); // the Parameters page's Advanced section, until the app closes
  terminal = $state<string[]>([]); // the CLI conversation on the Terminal page
  linkKeySet = $state<boolean | undefined>(); // the connected radio holds a link key; undefined before 2.0 firmware answers
  customPlan = $state<CustomPlan | undefined>(); // Tx only
  private rxList = $state<RxInfo[]>([]); // several receivers: what the Tx knows of each slot
  private rxListAt = 0; // when it was asked for last
  private rxListAfter = $state.raw<LinkStats | undefined>(); // the last sample before the list was read: the list is newer
  rxNames = $state<RxNames>({});
  selecting = $state<number | undefined>(); // the receiver that is being asked for its setup
  rxCopy = $state<{ slot?: number; checking?: boolean; done?: CopyResult[] }>({}); // the settings of one receiver on their way to the others
  private lastSample = $derived(this.stats.findLast((s) => s !== undefined));
  receivers = $derived(receiversOf(this.rxCount, this.rxList, this.lastSample === this.rxListAfter ? undefined : this.lastSample, this.rxNames)); // empty with one
  bench = $state<{ running: boolean; progress?: BenchmarkProgress; result?: BenchmarkResult; portFull?: boolean; error?: string }>({ running: false });
  private benchStop = false;
  scan = $state<{ running: boolean; ending?: boolean; bands: ScanBand[]; link: LinkChannel[]; error?: string }>({ running: false, bands: [], link: [] });
  private scanStop = false;
  private scanRun?: Promise<void>;
  history = $state<Recorded>({ list: [], records: {} });
  private historyRun?: Promise<void>;
  rxUpdate = $state<RxUpdate>({ running: false, step: 'asking', sent: 0, total: 0 });
  private rxUpdateRun?: Promise<void>;

  firmwareBase = $state(savedSource());
  manifest = $state<Manifest | undefined>();
  manifestError = $state(''); // why the list did not load, shown where the source is
  newRelease = $state(''); // came out after this desktop app

  private entry?: PortEntry;
  private link?: DeviceLink;
  private tx?: TxSession;
  private queue: Promise<unknown> = Promise.resolve();
  private talking?: Promise<unknown>; // the conversation going on now
  private gone = ''; // the radio was unplugged, with this message, until the next one is connected
  private saving = false; // a save waits in the queue: the option prefetch queued before it steps aside
  private keepAlive?: ReturnType<typeof setInterval>;

  // one CLI conversation at a time: option prefetch and user edits share the port
  private exclusive<T>(fn: () => Promise<T>): Promise<T> {
    // a stats stream being stopped still writes and reads the port: the CLI waits until it is done
    const go = async () => {
      await this.statsMoving;
      const talk = fn();
      const over = talk.then(() => {}, () => {}).then(() => { if (this.talking === over) this.talking = undefined; });
      this.talking = over;
      return talk;
    };
    const run = this.queue.then(go, go);
    this.queue = run.catch(() => undefined);
    return run;
  }

  // one line for the footer, and what went wrong; both are remembered for the report
  get status() {
    return this.statusNow;
  }
  set status(s: string) {
    if (s !== this.statusNow) note(s);
    this.statusNow = s;
  }
  get error() {
    return this.errorNow;
  }
  set error(s: string) {
    if (s !== this.errorNow) note(s && `error: ${s}`);
    this.errorNow = s;
  }

  get connected() {
    return this.state === 'connected' || this.state === 'busy';
  }

  // the version of a radio of a later major version than this tool: its settings may mean something else
  get newerRadio() {
    const runs = this.version?.txVersion || this.version?.rxVersion || '';
    return major(runs) > major(TOOL_VERSION) ? runs : '';
  }

  // the settings cannot be changed now
  get locked() {
    return this.state !== 'connected' || this.streaming || !!this.newerRadio;
  }

  param(name: string) {
    return this.params.find((p) => p.name === name);
  }

  // receivers of this ground radio, from Rx Count
  get rxCount() {
    const p = this.param('Rx Count');
    return p?.index !== undefined ? p.index + 1 : 1;
  }

  // a job is over. The radio can have been unplugged in it: what it still wrote down goes, and the message stays
  private jobOver() {
    if (this.tx) this.state = 'connected';
    else this.clear();
    if (this.gone) this.error = this.gone;
  }

  private fail(e: unknown) {
    this.error = this.gone || (e instanceof Error ? e.message : String(e));
  }

  // a receiver is talked to alone, in its settings session, which it opens only while it hears no Tx
  async connect(entry: PortEntry): Promise<void> {
    await this.disconnect();
    this.entry = entry;
    this.portKey = entry.key;
    this.state = 'connecting';
    this.error = '';
    const rx = entry.kind === 'tlrs-rx';
    // a remembered baud rate first, then the default and the others: a Tx which finds the speed itself answers at the first
    const txBauds = this.baud ? [this.baud] : [...new Set([entry.known?.baud ?? TX_BAUDS[0], ...TX_BAUDS, ...FAST_BAUDS])];
    const rxBauds = this.baud ? [this.baud] : [...RX_BAUDS, ...FAST_BAUDS];
    const tries = [
      ...(rx ? [] : txBauds.map((baud) => ({ baud, asRx: false }))),
      // also behind an adapter that told nothing: a receiver in transparent mode does not say what it is
      ...(rx || entry.kind === 'adapter' ? rxBauds.map((baud) => ({ baud, asRx: true })) : []),
    ];
    for (const { baud, asRx } of tries) {
      this.status = `Trying ${entry.label} at ${baud} baud…`;
      const link = new DeviceLink(entry.port);
      try {
        await link.open(baud);
      } catch (e) {
        this.fail(e);
        this.state = 'idle';
        this.status = '';
        return;
      }
      const tx = asRx ? new RxSession(link) : new TxSession(link);
      if (await tx.enterCommandMode()) {
        this.link = link;
        this.tx = tx;
        link.onLost = () => this.lost(link);
        this.state = 'busy'; // connected only once version and parameters are read: nothing else may use the CLI before
        this.status = `Connected to ${entry.label} at ${baud} baud`;
        try {
          await this.exclusive(() => this.refresh());
          this.rxNames = loadNames(this.radioKey);
        } finally {
          this.jobOver();
        }
        if (this.version?.onlyRx) {
          rememberRx(entry, this.version.rxName);
          // its session ends after 10 s without a byte; never in the middle of a save or another command
          this.keepAlive = setInterval(() => {
            void this.exclusive(async () => {
              if (this.state === 'connected' && this.tx instanceof RxSession) await this.tx.keepAlive();
            });
          }, 3000);
        } else if (this.version) {
          rememberTx(entry, this.version.txName, baud);
        }
        return;
      }
      await link.close();
    }
    this.state = 'idle';
    this.status = '';
    this.error = rx
      ? 'The receiver did not open its settings. It does only while it hears no Tx: switch its Tx off, then Connect.'
      : 'No TetherLRS radio answered on this port. A receiver does only while it hears no Tx: switch its Tx off, then Connect.';
  }

  async disconnect(): Promise<void> {
    clearInterval(this.keepAlive);
    this.keepAlive = undefined;
    await this.stopScan();
    await this.stopRxUpdate();
    if (this.tx) this.state = 'busy'; // or the Device page starts the stream again as soon as it stops
    if (this.streaming) await this.stopStats();
    if (this.tx && this.link?.isOpen) {
      try {
        await this.tx.exitCommandMode(); // gives the serial back to the data, as SiK's ATO
      } catch {
        // unplugged
      }
    }
    await this.link?.close();
    this.link = undefined;
    this.tx = undefined;
    await this.queue; // a job of that radio may still be ending
    this.gone = '';
    this.clear();
    this.bench = { running: false };
    this.scan = { running: false, bands: [], link: [] };
    this.rxUpdate = { running: false, step: 'asking', sent: 0, total: 0 };
  }

  // what is known of a radio
  private clear(): void {
    this.state = 'idle';
    this.stats = [];
    this.statsStopped = 0;
    this.version = undefined;
    this.params = [];
    this.options = {};
    this.unsaved = false;
    this.status = '';
    this.linkKeySet = undefined;
    this.customPlan = undefined;
    this.history = { list: [], records: {} };
  }

  // the Tx was unplugged: nothing more can go to it, so everything goes back without a word to the port
  private lost(link: DeviceLink): void {
    if (this.link !== link) return;
    clearInterval(this.keepAlive);
    this.keepAlive = undefined;
    this.link = undefined;
    this.tx = undefined;
    this.streaming = false;
    this.statsWanted = false;
    this.clear();
    this.bench = { running: false };
    this.scan = { running: false, bands: [], link: [] };
    this.error = this.gone = `${this.entry?.label ?? 'The radio'} was unplugged.`;
  }

  async refresh(): Promise<void> {
    if (!this.tx) return;
    this.version = await this.tx.version();
    this.params = await this.tx.params();
    this.options = {};
    // 2.0 firmware: the key and the plan are commands, not parameters; older firmware answers neither
    this.linkKeySet = await this.tx.linkKey();
    this.customPlan = this.version?.onlyRx ? undefined : await this.tx.customPlan();
    await this.readRxList();
  }

  private async readRxList(): Promise<void> {
    this.rxList = this.tx && !this.version?.onlyRx && this.rxCount > 1 ? await this.tx.rxList() : [];
    this.rxListAfter = this.lastSample;
  }

  private get radioKey() {
    return `${this.entry?.key}|${this.version?.txName}`;
  }

  // what the user calls a receiver, kept on this computer; without one it goes by its number
  nameRx(slot: number, name: string): void {
    this.rxNames = { ...this.rxNames, [slot]: name.trim() };
    if (this.entry?.kind !== 'demo') saveNames(this.radioKey, $state.snapshot(this.rxNames));
  }

  // a receiver that connected after the list was read tells its board a moment later
  private async askNewcomer(): Promise<void> {
    if (this.state !== 'connected' || performance.now() - this.rxListAt < 4000 || !newcomer(this.rxList, this.stats.at(-1))) return;
    this.rxListAt = performance.now();
    await this.withoutStats(() => this.readRxList());
    if (this.tx && statsPage(this.page)) await this.startStats();
  }

  // a command that holds the CLI: the stats stream stops first, and busy keeps the pages from starting it meanwhile
  private async withoutStats<T>(fn: () => Promise<T>): Promise<T> {
    this.state = 'busy';
    try {
      await this.stopStats();
      return await this.exclusive(fn);
    } finally {
      this.jobOver();
    }
  }

  // a longer conversation of the Firmware page with the ground radio
  async talk<T>(fn: (link: DeviceLink, tx: TxSession) => Promise<T>): Promise<T> {
    return this.withoutStats(async () => {
      if (!this.link?.isOpen || !this.tx) throw new Error('the ground radio is not connected');
      return fn(this.link, this.tx);
    });
  }

  get port() {
    return this.entry;
  }

  // the receiver the parameters and stats are of: the Tx asks it for its setup, which takes a few cycles
  async selectRx(slot: number): Promise<boolean> {
    if (this.selecting !== undefined) return false;
    const wanted = this.statsWanted;
    this.selecting = slot;
    const ok = await this.withoutStats(async () => {
      if (!this.tx) return false;
      const r = await this.tx.selectRx(slot);
      if (!r.ok) {
        this.error = `${this.receivers[slot]?.title}: ${r.message ?? 'not selected'}`;
        return false;
      }
      if (this.receivers[slot]?.connected) await this.tx.pickRx(slot);
      await this.refresh();
      this.error = '';
      return true;
    }).finally(() => (this.selecting = undefined));
    this.rxCopy = {};
    if (wanted) await this.startStats();
    return ok;
  }

  // what the receiver shown has, for the other connected ones too; not stored before Save
  async applyToReceivers(): Promise<void> {
    const from = this.receivers.find((r) => r.selected);
    const to = this.receivers.filter((r) => r.connected && !r.selected).map((r) => r.slot);
    if (!from || !to.length || this.state !== 'connected') return;
    const wanted = this.statsWanted;
    this.error = '';
    try {
      this.rxCopy = { slot: to[0] };
      const done = await this.withoutStats(async () => {
        if (!this.tx) return undefined;
        this.unsaved = true;
        return copyToReceivers(this.tx, $state.snapshot(this.params), from.slot, to, (slot, checking) => (this.rxCopy = { slot, checking }));
      });
      this.rxCopy = { done };
    } catch (e) {
      this.rxCopy = {};
      this.fail(e);
    }
    if (wanted && this.tx) await this.startStats();
  }

  // the Tx into bind mode; with a slot the receiver binding now gets it, else it keeps its own
  async bind(slot?: number): Promise<boolean> {
    const wanted = this.statsWanted;
    const ok = await this.withoutStats(async () => {
      if (!this.tx) return false;
      const r = await this.tx.bind(slot);
      if (!r.ok) {
        this.error = `Bind: ${r.message ?? 'not started'}`;
        return false;
      }
      this.binding = true; // before connected again: no stats stream while it binds
      this.status = `Binding${slot !== undefined && this.rxCount > 1 ? ` a receiver to slot ${slot}` : ''}: power the receiver in bind mode. The Tx restarts when done.`;
      this.error = '';
      return true;
    });
    if (ok) void this.afterBind();
    else if (wanted) await this.startStats();
    return ok;
  }

  // once a receiver has bound the Tx restarts, out of its command mode: the tool goes in again
  private async afterBind(): Promise<void> {
    try {
      for (let t = 0; t < BIND_WATCH_S && this.tx; t += 2) {
        await sleep(2000);
        const back = await this.exclusive(async () => {
          if (!this.tx) return true;
          if (await this.tx.version()) return false; // it answers: still binding
          if (!(await this.tx.enterCommandMode())) return false;
          await this.refresh();
          this.status = 'Bound: the Tx restarted with the receiver';
          return true;
        });
        if (back) break;
      }
    } finally {
      this.binding = false;
    }
    if (this.tx && statsPage(this.page)) await this.startStats();
  }

  async setLinkKey(key: string): Promise<boolean> {
    return this.exclusive(async () => {
      if (!this.tx) return false;
      this.state = 'busy';
      try {
        const r = await this.tx.setLinkKey(key);
        if (!r.ok) {
          this.error = `Link key: ${r.message ?? 'not accepted'}`;
          return false;
        }
        this.linkKeySet = key !== 'none';
        this.unsaved = true;
        this.error = '';
        return true;
      } finally {
        this.jobOver();
      }
    });
  }

  async setCustomPlan(cp: CustomPlan): Promise<boolean> {
    return this.exclusive(async () => {
      if (!this.tx) return false;
      this.state = 'busy';
      try {
        const r = await this.tx.setCustomPlan(cp);
        if (!r.ok) {
          this.error = `Custom plan: ${r.message ?? 'not accepted'}`;
          return false;
        }
        this.customPlan = r.plan;
        this.unsaved = true;
        this.error = '';
        return true;
      } finally {
        this.jobOver();
      }
    });
  }

  // the loopback test: the receiver into loopback, the stream paced through the data port, then everything back
  async startBenchmark(opts: BenchmarkOptions): Promise<void> {
    if (this.bench.running) return;
    const wanted = this.statsWanted;
    await this.stopStats();
    this.benchStop = false;
    this.bench = { running: true };
    await this.exclusive(async () => {
      if (!this.tx || !this.link) return void (this.bench = { running: false });
      this.state = 'busy';
      try {
        const on = await this.tx.setParam('Rx Test', 1);
        if (!on.ok) throw new Error(`the receiver did not take Rx Test = loopback: ${on.message ?? 'not accepted'}`);
        try {
          const result = await runLoopback(this.link, this.tx, opts, (progress) => (this.bench = { running: true, progress }), () => this.benchStop);
          if (!this.tx) throw new Error(this.gone);
          // ten bits a byte on an adapter's wire; a radio's own USB has no such speed
          const portFull = this.entry?.kind === 'adapter' && result.receivedBps > 0.09 * this.link.baudRate;
          this.bench = { running: false, result, portFull };
        } finally {
          const off = await this.tx?.setParam('Rx Test', 0);
          if (off && !off.ok) this.error = 'The receiver is still in loopback: set Test to off under Advanced.';
          await this.refresh();
        }
      } catch (e) {
        const gone = 'the ground radio was unplugged. Restart the receiver: it is still in loopback, and its port gets nothing';
        this.bench = { running: false, error: !this.tx ? gone : e instanceof Error ? e.message : String(e) };
      } finally {
        this.jobOver();
      }
    });
    if (wanted) await this.startStats();
  }

  stopBenchmark(): void {
    this.benchStop = true;
  }

  // the channel scan: the link stops for it, the receiver comes back a second or two after it
  startScan(): Promise<void> {
    this.scanRun ??= this.runScan().finally(() => (this.scanRun = undefined));
    return this.scanRun;
  }

  stopScan(): Promise<void> {
    this.scanStop = true;
    return this.scanRun ?? Promise.resolve();
  }

  private async runScan(): Promise<void> {
    this.scanStop = false;
    this.scan = { running: true, bands: [], link: [] };
    try {
      await this.withoutStats(async () => {
        if (!this.tx) return;
        const heard = !!this.version?.rxConnected; // without a link nothing arrives or gets lost
        this.scan.link = (await this.tx.linkChannels()).map((c) => (heard ? c : { ...c, good: undefined }));
        const r = await this.tx.scan((p) => (this.scan.bands = addPass(this.scan.bands, p)), () => this.scanStop);
        if (!r.ok) this.scan.error = r.message;
        else {
          this.scan.ending = true; // the link is coming back
          await sleep(2000);
          if (this.tx) await this.refresh();
        }
      });
    } catch (e) {
      this.scan.error = e instanceof Error ? e.message : String(e);
    }
    this.scan.running = this.scan.ending = false;
    if (this.tx && statsPage(this.page)) await this.startStats();
  }

  // the sessions the ground radio has, asked for when their page opens
  loadHistory(): Promise<void> {
    return this.withoutStats(async () => {
      if (!this.tx) return;
      const r = await this.tx.history();
      const now = this.history.list.find((f) => f.now)?.number;
      const records = { ...this.history.records };
      if (now !== undefined) delete records[now]; // it went on
      this.history = { list: typeof r === 'string' ? [] : r, why: typeof r === 'string' ? r : undefined, asked: true, records };
    }).catch((e) => {
      this.fail(e);
      if (this.tx && !this.history.asked) this.history.why = 'The ground radio did not answer.';
    });
  }

  // one of them, second by second; asked for another one meanwhile, the first one stops
  async loadSession(number: number): Promise<void> {
    if (this.history.records[number] || this.history.loading === number) return;
    this.history.loading = number;
    this.history.failed = undefined;
    this.history.lines = 0;
    await this.historyRun;
    if (this.history.loading !== number) return;
    this.historyRun = this.withoutStats(async () => {
      if (!this.tx) return;
      const r = await this.tx.session(number, (n) => { if (this.history.loading === number) this.history.lines = n; }, () => this.history.loading !== number);
      if (r) this.history.records = { ...this.history.records, [number]: $state.snapshot(r) as SessionRecord };
    }).catch((e) => this.fail(e)).finally(() => {
      this.historyRun = undefined;
      if (this.history.loading !== number) return;
      this.history.loading = undefined;
      if (!this.history.records[number]) this.history.failed = number;
    });
    await this.historyRun;
  }

  // a new firmware for the receiver over the link; the ground radio's own goes by the Firmware page's session
  startRxUpdate(info: FirmwareInfo): Promise<void> {
    this.rxUpdateRun ??= this.runRxUpdate(info).finally(() => (this.rxUpdateRun = undefined));
    return this.rxUpdateRun;
  }

  stopRxUpdate(): Promise<void> {
    this.rxUpdate.stopping = true;
    return this.rxUpdateRun ?? Promise.resolve();
  }

  private async runRxUpdate(info: FirmwareInfo): Promise<void> {
    this.rxUpdate = { running: true, step: 'asking', sent: 0, total: 0 };
    this.error = '';
    note(`${this.version?.rxName}, ${this.version?.rxVersion}: ${info.env} ${info.version} over the link`);
    const left = pace();
    const progress = (step: RxUpdateStep, sent: number, total: number) => Object.assign(this.rxUpdate, { step, sent, total, leftS: left(step, sent, total) });
    let r: RxUpdateResult = { ok: false, message: 'the ground radio is not connected' };
    try {
      const image = await loadImage(this.firmwareBase, info, false);
      r = await this.withoutStats(async () => {
        if (!this.link) return r;
        const result = await updateReceiver(this.link, image, progress, () => !!this.rxUpdate.stopping);
        if (this.tx) await this.refresh();
        return result;
      });
    } catch (e) {
      r = { ok: false, message: e instanceof Error ? e.message : String(e) };
    }
    const done = r.message === 'already' ? `The receiver runs this very firmware already, ${info.version}.` : `The receiver runs ${info.version} now.`;
    note(r.ok ? done : `not updated: ${r.message}`);
    this.rxUpdate = { running: false, step: 'asking', sent: 0, total: 0, ...(r.ok ? { done } : { error: r.message }) };
    if (this.tx && statsPage(this.page)) await this.startStats();
  }

  async loadOptions(name: string): Promise<ParamOptions | undefined> {
    return this.exclusive(async () => {
      if (!this.tx || !this.connected || this.streaming || this.saving) return undefined;
      if (!this.options[name]) this.options[name] = await this.tx.options(name);
      return this.options[name];
    });
  }

  async setParam(name: string, value: string | number): Promise<boolean> {
    return this.exclusive(() => this.setParamNow(name, value));
  }

  private async setParamNow(name: string, value: string | number): Promise<boolean> {
    if (!this.tx) return false;
    this.state = 'busy';
    try {
      const r = await this.tx.setParam(name, value);
      this.rxCopy = {};
      if (!r.ok || !r.param) {
        this.error = `${name}: ${r.message ?? 'not accepted'}`;
        return false;
      }
      this.error = r.message ? `${name}: ${r.message}` : '';
      const i = this.params.findIndex((p) => p.name === name);
      if (i >= 0) this.params[i] = r.param;
      this.unsaved = true;
      // allowed values of other parameters can depend on this one
      this.options = {};
      if (name === 'Rx Count') {
        this.params = await this.tx.params(); // more than one takes Speed off Auto
        await this.readRxList();
      }
      return true;
    } finally {
      this.jobOver();
    }
  }

  // common parameters restart Tx and receiver; the Tx is then back in data mode, so the tool goes in again
  // in the queue like every CLI conversation: a prefetch writing during the restart would break the silence +++ needs
  async save(): Promise<void> {
    if (!this.tx || !this.link || !this.entry) return;
    this.saving = true;
    this.state = 'busy';
    this.status = 'Saving…';
    let lost = false;
    try {
      await this.exclusive(async () => {
        if (!this.tx) return;
        await this.tx.store();
        this.unsaved = false;
        this.rxCopy = {};
        let back = false;
        // it restarts when the receivers have the settings, 15 s or more in the slowest mode, and its CLI goes on until then
        for (let i = 0, silent = 0; i < 12 && silent < 3 && !back; i++) {
          await sleep(1500);
          back = await this.tx.enterCommandMode(i === 11);
          if (!back && !this.tx.echoed) silent++;
        }
        if (!back) {
          this.error = `Saved, but the ${this.version?.onlyRx ? 'receiver' : 'Tx'} did not answer after its restart. Connect again.`;
          lost = true;
          return;
        }
        await this.refresh();
        this.status = 'Saved';
      });
    } catch (e) {
      this.fail(e);
    } finally {
      this.saving = false;
      this.jobOver();
    }
    if (lost) await this.disconnect();
  }

  // a CLI command typed by the user; the ones that would end the session go through the pages instead
  async runCommand(cmd: string): Promise<void> {
    const c = cmd.trim();
    if (!this.tx || !c || this.streaming) return;
    const say = (...lines: string[]) => (this.terminal = [...this.terminal, ...lines].slice(-1000));
    if (/^(exit|ato|systemboot|stats|scan)$/i.test(c)) {
      say(`> ${c}`, `  ${c === 'stats' ? 'use the Link page' : c === 'scan' ? 'use the Test page' : c === 'systemboot' ? 'use the Firmware page' : 'use Disconnect'} for this`);
      return;
    }
    if (c === 'pstore') {
      say(`> ${c}`);
      await this.save();
      say(this.error ? `  ${this.error}` : '  stored');
      return;
    }
    await this.exclusive(async () => {
      if (!this.tx) return;
      say(`> ${c}`, ...(await this.ask(c)));
    });
    if (/^p\s+\S+\s*=\s*[^?\s]/i.test(c) || /^ATS\d+=/i.test(c)) {
      this.unsaved = true;
      await this.exclusive(() => this.refresh());
    }
  }

  // the lines a command answers, without its echo and the ">" line; the receiver's log comes over the air, with pauses
  private async ask(c: string): Promise<string[]> {
    const [quiet, most] = c === 'log rx' ? [3200, 20000] : /^history\b/.test(c) ? [700, 120000] : [300, 6000];
    const out = await this.tx!.command(c, quiet, most);
    const lines = out.replace(/\r/g, '').split('\n').filter((l, i) => !(i === 0 && l.startsWith(c)) && l !== '>');
    return lines.filter((l, i, a) => l !== '' || i < a.length - 1);
  }

  // all a bug report needs as one text; a connected radio is asked for its settings and both event logs
  async report(): Promise<string> {
    const answers: ReportParts['answers'] = [];
    if (this.tx) {
      await this.withoutStats(async () => {
        if (!this.tx) return;
        this.version = (await this.tx.version()) ?? this.version;
        const rx = !!this.version?.rxConnected && !this.version.onlyRx;
        for (const command of ['pl', 'log', ...(rx ? ['log rx'] : []), ...(this.rxCount > 1 ? ['rxlist'] : [])]) {
          answers.push({ command, text: (await this.ask(command)).join('\n') });
        }
      });
    }
    const e = this.entry;
    return buildReport(
      {
        tool: TOOL_VERSION,
        runsOn: `${isDesktop ? 'desktop app' : 'browser'}, ${systemOf(navigator.userAgent)}`,
        at: new Date(),
        port: e && [e.label, e.via, e.detail].filter(Boolean).join(', '),
        version: this.version,
        answers,
        stats: this.stats,
        terminal: this.terminal,
        notes: journal(),
      },
      this.params.filter((p) => p.kind === 'phrase').map((p) => p.text),
    );
  }

  // start and stop come from pages opening and closing in any order: one step at a time, towards the last request
  private statsWanted = false;
  private statsMoving?: Promise<void>;
  private statsStopped = 0; // when the stream last stopped: that time shows as a gap when it starts again

  startStats(): Promise<void> {
    return this.wantStats(true);
  }

  stopStats(): Promise<void> {
    return this.wantStats(false);
  }

  private wantStats(on: boolean): Promise<void> {
    // a receiver alone has no link to measure, and a scan has the CLI
    this.statsWanted = on && !this.version?.onlyRx && !this.binding && !this.scan.running && !this.rxUpdate.running;
    this.statsMoving ??= (async () => {
      while (this.tx && this.streaming !== this.statsWanted) {
        if (this.statsWanted && this.talking) {
          await this.talking; // a page opened meanwhile: its stream would run into the answers
          this.statsWanted &&= !this.version?.onlyRx; // told only now
        } else if (this.statsWanted) {
          this.stats = resumeHistory(this.stats, this.statsStopped, Date.now());
          this.streaming = true;
          await this.tx.startStats((s) => {
            this.stats = [...this.stats.slice(-119), s]; // one minute at 2 per second
            void this.askNewcomer();
          });
        } else {
          this.streaming = false;
          await this.tx.stopStats();
          this.statsStopped = Date.now();
        }
      }
    })().finally(() => (this.statsMoving = undefined));
    return this.statsMoving;
  }

  async loadFirmwareList(): Promise<void> {
    this.manifestError = '';
    // back to the default: forget the other source even while the site cannot be reached
    if (this.firmwareBase === DEFAULT_FIRMWARE_BASE) saveSource(this.firmwareBase);
    try {
      this.manifest = await loadManifest(this.firmwareBase);
      saveSource(this.firmwareBase);
    } catch (e) {
      this.manifest = undefined;
      this.manifestError = e instanceof Error ? e.message : String(e);
    }
  }

  // the firmware lists of the site carry the version of their release, and the desktop app comes out with it. A candidate
  // looks at both: its own list goes away when its release is out
  async checkForUpdate(): Promise<void> {
    for (const at of new Set(['', CANDIDATE])) {
      const list = await loadManifest(`${SITE}${at}firmware/latest/`).catch(() => ({})); // offline: no word about it
      const out = Object.values(list)[0]?.version ?? '';
      if (isNewer(out, this.newRelease || TOOL_VERSION)) this.newRelease = out;
    }
  }

  // the connected Tx to its ROM bootloader by command, the port handed over to the Firmware page's esptool session
  async handOverForFlash(): Promise<void> {
    if (!this.tx) return;
    await this.stopStats();
    await this.tx.systemBoot();
    await this.link?.close();
    this.link = undefined;
    this.tx = undefined;
    this.version = undefined;
    this.params = [];
    this.state = 'idle';
    this.status = '';
  }
}

export const app = new App();
