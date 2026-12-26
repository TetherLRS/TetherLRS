// What the tool does with a TetherLRS Tx: SiK-style escape into the CLI, parameters, stats, bootloader.

import { DeviceLink, sleep } from './link';
import { parseRxList, type RxInfo } from './cli-parse';
import {
  cliName,
  parseParamLine,
  parseParamList,
  parseParamOptions,
  parseCustomPlan,
  parseLinkKey,
  parseStatsLine,
  parseVersion,
  type CustomPlan,
  type DeviceVersion,
  type LinkStats,
  type Param,
  type ParamOptions,
} from './cli-parse';
import { parseSession, parseHistory, type Session, type SessionRecord } from './history';
import { parseLinkChannels, parseScanLine, type LinkChannel, type ScanPass } from './scan';

export const TX_BAUDS = [115200, 57600, 230400]; // the default first, then SiK's 57600
export const FAST_BAUDS = [460800, 921600]; // a radio has them only where somebody chose them: tried last
const FIRST_ANSWER_MS = 1000; // of a command: a busy PC or a slow adapter may take that long
const GUARD_MS = 1100; // the firmware wants 1 s of silence before and after "+++"

// before "+++", for a Tx with Tx Ser Baudrate = auto: it finds the port's speed by bytes which are not whole at another,
// and "+++" can look whole at every one of them. These never do. Without a CLI they go to the receiver, where they mean
// nothing: no "R" and no "#", which INAV's MSP ports act on, also as they are read at a wrong speed. The firmware's
// tests (firmware/test/test_serial_auto.cpp) have the same bytes
const SPEED_CALL = Uint8Array.from(
  '596db04537a874d3d4c7f038e73b683d9bf1573a2626855fdcebdf0bbc12f94bd8301e797e4bf23bda6f67a68b84b256bddcdda5795815da084ce5a10bb3bb4c'
    .match(/../g)!
    .map((h) => parseInt(h, 16)),
);

export interface SetResult {
  ok: boolean;
  message?: string; // the firmware's err: or warn: text
  param?: Param;
}

export class TxSession {
  private statsStop?: () => void;
  echoed = false; // the last +++ found the CLI in command mode already

  constructor(readonly link: DeviceLink) {}

  // true when the CLI answers, also if it already was in command mode
  // already: whether one that was in command mode before counts, as it does not once the Tx should have restarted
  async enterCommandMode(already = true): Promise<boolean> {
    for (let i = 0; i < 4; i++) {
      await this.link.writeBytes(SPEED_CALL);
      await sleep(50);
    }
    await sleep(GUARD_MS);
    this.link.take();
    await this.link.write('+++');
    const answer = await this.link.waitFor(/OK\r?\n|\+\+\+/, GUARD_MS + 800);
    this.echoed = answer !== undefined && !/OK\r?\n/.test(answer);
    if (!this.echoed) return answer !== undefined;
    // finish that line
    await this.link.write('\r');
    await this.link.waitQuiet(150, 1000);
    return already;
  }

  async command(cmd: string, quietMs = 250, maxMs = 3000): Promise<string> {
    this.link.take();
    await this.link.write(cmd + '\r');
    return this.link.waitQuiet(quietMs, maxMs, FIRST_ANSWER_MS);
  }

  async version(): Promise<DeviceVersion | undefined> {
    return parseVersion(await this.command('v'));
  }

  async params(group?: 'rx'): Promise<Param[]> {
    return parseParamList(await this.command(group ? `pl ${group}` : 'pl', 300, 6000));
  }

  async options(name: string): Promise<ParamOptions> {
    return parseParamOptions(await this.command(`p ${cliName(name)} = ?`));
  }

  async setParam(name: string, value: string | number): Promise<SetResult> {
    const out = await this.command(`p ${cliName(name)} = ${value}`);
    const err = /err: (.*?)\r?$/m.exec(out);
    if (err) return { ok: false, message: err[1] };
    const param = out.split('\n').map(parseParamLine).find((p) => p?.name === name);
    const warn = /warn: (.*?)\r?$/m.exec(out);
    return { ok: param !== undefined, message: warn?.[1], param };
  }

  // the Tx restarts when a common parameter changed, and is then back in data mode
  async store(): Promise<string> {
    return this.command('pstore', 400, 4000);
  }

  // the link key: set or not, never shown; 64 hex digits set it, 'none' clears it; pstore keeps it
  async linkKey(): Promise<boolean | undefined> {
    return parseLinkKey(await this.command('linkkey'));
  }

  async setLinkKey(key: string): Promise<SetResult> {
    const out = await this.command(`linkkey = ${key}`);
    const err = /err: (.*?)\r?$/m.exec(out);
    if (err) return { ok: false, message: err[1] };
    return { ok: parseLinkKey(out) !== undefined };
  }

  // the plan Region = custom runs, Tx only; pstore keeps it
  async customPlan(): Promise<CustomPlan | undefined> {
    return parseCustomPlan(await this.command('customplan'));
  }

  async setCustomPlan(cp: CustomPlan): Promise<SetResult & { plan?: CustomPlan }> {
    const out = await this.command(`customplan = ${cp.centreKHz}/${cp.spanKHz}/${cp.lbt ? 1 : 0}/${cp.maxDbm}`); // the CLI ends a line at a comma
    const err = /err: (.*?)\r?$/m.exec(out);
    if (err) return { ok: false, message: err[1] };
    const plan = parseCustomPlan(out);
    return { ok: plan !== undefined, plan };
  }

  // several receivers: what the Tx knows of each slot, which one its parameters and stats are of, binding a slot
  async rxList(): Promise<RxInfo[]> {
    return parseRxList(await this.command('rxlist'));
  }

  async selectRx(slot: number): Promise<SetResult> {
    const out = await this.command(`setrx = ${slot}`);
    const err = /err: (.*?)\r?$/m.exec(out);
    if (err) return { ok: false, message: err[1] };
    return { ok: /selected/.test(out) };
  }

  // selected, and its settings read: false when it does not answer. What was set last still goes to the one before
  async pickRx(slot: number, maxMs = 12000): Promise<boolean> {
    if (!(await this.selectRx(slot)).ok) return false;
    for (const end = performance.now() + maxMs; performance.now() < end; ) if ((await this.version())?.rxConnected) return true;
    return false;
  }

  // with a slot the receiver binding now gets it, else it keeps its own
  async bind(slot?: number): Promise<SetResult> {
    const out = await this.command(slot !== undefined ? `bind = ${slot}` : 'bind');
    const err = /err: (.*?)\r?$/m.exec(out);
    if (err) return { ok: false, message: err[1] };
    return { ok: /bind mode/.test(out) };
  }

  // the channels the link hops over, none from a firmware that says it otherwise
  async linkChannels(): Promise<LinkChannel[]> {
    return parseLinkChannels(await this.command('listfreqs'));
  }

  // the link stands still while the Tx listens to the channels, until stop() says so or its own minute is over
  async scan(onPass: (p: ScanPass) => void, stop: () => boolean): Promise<SetResult> {
    let pending = '';
    let result: SetResult | undefined;
    const off = this.link.onText((text) => {
      const lines = (pending + text).split('\n');
      pending = lines.pop() ?? '';
      for (const line of lines) {
        const pass = parseScanLine(line);
        if (pass) onPass(pass);
        else if (/scan stopped/.test(line)) result = { ok: true };
        else if (/invalid cmd/.test(line)) result = { ok: false, message: 'this firmware has none, update the ground radio' };
        else if (/err: /.test(line)) result = { ok: false, message: line.replace(/.*err: /, '').trim() };
      }
    });
    try {
      await this.link.write('scan\r');
      let end = performance.now() + 70000;
      let asked = false;
      while (!result && this.link.isOpen && performance.now() < end) {
        if (!asked && stop()) {
          asked = true;
          end = performance.now() + 3000;
          await this.link.write('x'); // any character ends it
        }
        await sleep(50);
      }
      return result ?? { ok: false, message: 'the ground radio does not answer' };
    } finally {
      off();
      this.link.take();
    }
  }

  // the sessions the ground radio has written down; a text says why there are none
  async history(): Promise<Session[] | string> {
    return parseHistory(await this.command('history', 700, 20000));
  }

  // one of them, second by second; it comes at the serial port's speed. undefined: it did not come whole, or was stopped
  async session(number: number, onLines: (lines: number) => void, stop: () => boolean): Promise<SessionRecord | undefined> {
    let text = '';
    let last = performance.now();
    const off = this.link.onText((t) => {
      text += t;
      last = performance.now();
    });
    try {
      this.link.take();
      await this.link.write(`history ${number}\r`);
      while (this.link.isOpen && performance.now() - last < 3000) {
        const tail = text.slice(-60);
        if (/end, \d+ lines\r?\n/.test(tail) || /err: .*\n/.test(tail)) break;
        if (stop()) {
          await this.link.write('x'); // any character ends it
          await this.link.waitQuiet(200, 1000);
          return undefined;
        }
        onLines(text.split('\n').length);
        await sleep(100);
      }
      const r = parseSession(text);
      return r?.whole ? r : undefined;
    } finally {
      off();
      this.link.take();
    }
  }

  async exitCommandMode(): Promise<void> {
    await this.link.write('exit\r');
    await this.link.waitQuiet(150, 1000);
  }

  // C3 and S3 Tx: restarts into the ROM bootloader, on the same serial pins
  async systemBoot(): Promise<void> {
    await this.link.write('systemboot\r');
    await sleep(300);
  }

  async startStats(onStats: (s: LinkStats) => void): Promise<void> {
    let pending = '';
    this.statsStop = this.link.onText((text) => {
      pending += text;
      const lines = pending.split('\n');
      pending = lines.pop() ?? '';
      for (const line of lines) {
        const s = parseStatsLine(line);
        if (s) onStats(s);
      }
    });
    await this.link.write('stats\r');
  }

  async stopStats(): Promise<void> {
    if (!this.statsStop) return;
    this.statsStop();
    this.statsStop = undefined;
    await this.link.write('x'); // any character ends the stream
    await this.link.waitQuiet(150, 1000);
  }
}
