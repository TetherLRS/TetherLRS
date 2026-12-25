// The Firmware page: every radio on this computer, what it runs (ExpressLRS, mLRS or TetherLRS), and TetherLRS onto
// it as the receiver or the ground radio.
//
// Looking at the ports changes nothing: listening tells a TetherLRS Tx (its HEARTBEAT) from a receiver (RADIO_STATUS),
// "+++" gives a Tx's name, a MAVLink question that arms nothing confirms a TetherLRS or mLRS receiver. Identify then takes the radio to its ROM bootloader (its own USB resets it there; a
// TetherLRS Tx by command, a receiver by MAVLink, ExpressLRS by "bl", anything else held there by its boot button),
// keeps that one esptool session open and reads the start of the firmware to say what it is.

import { app } from '$lib/app.svelte';
import { identifyTx, questionOn } from '$lib/device/identify';
import { DeviceLink } from '$lib/device/link';
import { TxSession } from '$lib/device/tx';
import { forget, listPorts, rememberRx, rememberTx, type PortEntry } from '$lib/serial/ports';
import { openPassthrough } from '$lib/serial/passthrough';
import { note } from '$lib/journal';
import type { Running } from './detect';
import { elrsToBootloader, romAnswers } from './elrs';
import { keyBytes, randomStamp, writeBindPhrase } from './bindphrase';
import { chooseEnv, keepsSettings, loadImage, type FirmwareInfo } from './manifest';
import { HEARTBEAT, listen, probeReceiver, RADIO_STATUS, receiverToBootloader, versionText } from './mavlink';
import { RomSession, type Progress } from './rom-session';

export interface Found extends Partial<Running> {
  how: 'connected' | 'seen' | 'cli' | 'mavlink' | 'flash' | 'bl' | 'rom' | 'flashed';
  family?: Running['family'];
  baud?: number; // a receiver that answered at another rate than RX_BAUD
}

export interface Radio {
  entry: PortEntry;
  found?: Found;
  checking?: boolean;
}

// how a radio gets to its bootloader without its button
export const byCommand = (f?: Found) => f?.family === 'TetherLRS' && f.role === 'Tx';
export const byMavlink = (f?: Found) => f?.how === 'mavlink' || (f?.role === 'Rx' && (f.family === 'TetherLRS' || f.family === 'mLRS'));

const RX_BAUD = 115200; // the receiver's serial as it leaves the factory, and what a flight controller passes through
const RX_BAUDS_OTHER = [57600, 230400]; // the rest of Rx Ser Baudrate

// a flight controller is never asked itself: only the radio behind its passthrough
function closedFc(e: PortEntry): void {
  if (e.kind === 'fc' && e.passthrough === undefined) {
    throw new Error('A flight controller: open the passthrough to the UART of its radio first (step 0).');
  }
}

const within = <T>(p: Promise<T>, ms: number) =>
  Promise.race([p.catch(() => undefined), new Promise<undefined>((r) => setTimeout(() => r(undefined), ms))]);

class Radios {
  list = $state<Radio[]>([]);
  key = $state('');
  role = $state<'Tx' | 'Rx'>('Rx');
  env = $state('');
  busy = $state(false); // a job on the selected radio (identify, back up, flash): the others wait
  inRom = $state(false); // the selected radio sits in its ROM bootloader, the session open
  chip = $state(''); // as esptool describes it, e.g. ESP8285H16
  family = $state(''); // ESP8266, ESP32, ESP32-C3, ESP32-S3
  log = $state<string[]>([]);
  progress = $state(0);
  phrase = $state(''); // the bind phrase for the next flash: kept while the app runs, never stored
  linkKey = $state(''); // 64 hex digits written with the phrase; empty: the radio drops the key it held
  rxSlot = $state<number | undefined>(); // a receiver's reply slot written with the phrase; undefined: it keeps its own
  rxCount = $state<number | undefined>(); // and the receivers on its link

  private session?: RomSession;

  get selected(): Radio | undefined {
    return this.list.find((r) => r.entry.key === this.key);
  }

  private cb(): Progress {
    return {
      log: (l) => {
        this.log = [...this.log.slice(-200), l];
        note(`firmware, ${this.selected?.entry.label ?? 'no port'}: ${l}`);
      },
      progress: (done, total) => (this.progress = total ? done / total : 0),
    };
  }

  private stale = false; // ports came or went during a job

  private async run(fn: () => Promise<void>): Promise<void> {
    if (this.busy) return;
    this.busy = true;
    app.error = '';
    try {
      const question = this.selected && questionOn(this.selected.entry.key);
      if (question) {
        this.cb().log('the Device page is still asking this port: waiting for it');
        await within(question, 20000);
      }
      await fn();
    } catch (e) {
      app.error = e instanceof Error ? e.message : String(e);
    } finally {
      this.busy = false;
    }
    if (app.page !== 'firmware') await this.release();
    if (this.stale) void this.portsChanged();
  }

  private ports = async () => (await listPorts()).filter((p) => p.kind !== 'demo');

  // the ports, nothing asked: what each one runs comes out of Identify, on the user's click
  async scan(): Promise<void> {
    if (this.busy) return;
    await this.release();
    app.error = '';
    this.log = [];
    this.progress = 0;
    this.stale = false;
    this.list = (await this.ports()).map((entry) => this.seed({ entry }));
    if (!this.list.some((r) => r.entry.key === this.key)) this.key = this.list[0]?.entry.key ?? '';
    this.pick();
  }

  // the Tx this app is connected to is known already, and a radio the Device page found answering on this port
  private seed(r: Radio): Radio {
    const { known, receiver } = r.entry;
    if (app.connected && app.portKey === r.entry.key && app.version) {
      r.found = { family: 'TetherLRS', role: 'Tx', name: app.version.txName.replace(/ TX$/i, ''), version: app.version.txVersion, how: 'connected' };
    } else if (known) {
      r.found = { family: 'TetherLRS', role: 'Tx', name: known.txName.replace(/ TX$/i, ''), how: 'seen' };
    } else if (receiver) {
      // MAVLink alone cannot tell TetherLRS from mLRS: only a board read from its flash says it
      r.found = receiver.name ? { family: 'TetherLRS', role: 'Rx', name: receiver.name, how: 'seen' } : { role: 'Rx', how: 'mavlink' };
    }
    return r;
  }

  // a radio plugged in or pulled out: the ones still there keep what is known of them
  async portsChanged(): Promise<void> {
    if (this.busy) {
      this.stale = true; // after the job
      return;
    }
    this.stale = false;
    const ports = await this.ports();
    const there = new Set(ports.map((p) => p.key));
    if (!there.has(this.key) && this.session) {
      this.cb().log('unplugged');
      await this.release();
    }
    const known = new Map(this.list.map((r) => [r.entry.key, r]));
    this.list = ports.map((entry) => known.get(entry.key) ?? this.seed({ entry }));
    if (!there.has(this.key)) {
      this.key = this.list[0]?.entry.key ?? '';
      this.pick();
    }
  }

  select(key: string): void {
    if (key === this.key || this.busy) return;
    void this.release();
    this.key = key;
    this.pick();
  }

  // what it runs, without restarting it where it can answer: its ROM if it sits there already (boot button), a TetherLRS
  // Tx by +++ (name and version from its CLI), a TetherLRS or mLRS receiver by a MAVLink question that changes nothing.
  // Only ExpressLRS has to restart into its bootloader to say what it is, and a radio on its own USB to be read.
  async identify(): Promise<void> {
    const r = this.selected;
    if (!r) return;
    this.log = [];
    this.progress = 0;
    await this.run(async () => {
      await this.release();
      const e = r.entry;
      closedFc(e);
      if (app.connected && app.portKey === e.key && app.version) {
        this.seed(r);
        this.cb().log('the Tx the Device page is connected to');
        return this.pick();
      }
      if (e.nativeUsb && !e.known) return this.openRom(r, 115200); // a Tx found on its USB answers there
      r.checking = true;
      try {
        // listening first, which a ROM held by its button does not mind either: a TetherLRS or mLRS radio talks on its
        // own, and the questions at other rates are noise to it
        this.cb().log('listening');
        const heard = (await within(listen(e.port, RX_BAUD, 1500), 4000)) ?? [];
        const sendsHeartbeat = heard.includes(HEARTBEAT);
        const sendsStatus = !sendsHeartbeat && heard.includes(RADIO_STATUS);
        if (!sendsHeartbeat && !sendsStatus) {
          const rom = await this.romRate(e.port, false); // a ROM keeps the rate of the first bytes it hears
          if (rom) return await this.openRom(r, rom);
        }
        if (!sendsStatus) {
          this.cb().log('asking what it runs');
          const tx = await within(identifyTx(e.port, sendsHeartbeat ? RX_BAUD : e.known?.baud), 12000);
          if (tx) {
            rememberTx(e, tx.txName, tx.baud); // the Device page shows it at once
            r.found = { family: 'TetherLRS', role: 'Tx', name: tx.txName.replace(/ TX$/i, ''), version: tx.txVersion, how: 'cli' };
            this.cb().log(`a TetherLRS Tx, ${r.found.name} ${tx.txVersion ?? ''}: it keeps running`);
            return this.pick();
          }
        }
        if (sendsStatus) this.cb().log('it sends RADIO_STATUS: asking it as a receiver');
        const rx = await within(probeReceiver(e.port, RX_BAUD), 8000);
        if (rx) return this.receiverFound(r, rx.version);
        const name = (await within(elrsToBootloader(e.port), 4000)) ?? undefined;
        if (name) r.found = { family: 'ExpressLRS', role: 'Rx', name, how: 'bl' };
        const after = await this.romRate(e.port);
        // an ESP8285 restarts into its ROM, which then hears our 115200 first; an ESP32 goes to ExpressLRS's own
        // updater instead, at 420000, which answers like esptool's stub but reads nothing (flash id 0, no read)
        if (name && after === 420000) {
          throw new Error(
            `${name} went to ExpressLRS's own updater, which cannot be read or backed up. For its first TetherLRS: power it off, hold its boot button while powering it on, then Identify. After that TetherLRS restarts by command, no button.`,
          );
        }
        if (after) return await this.openRom(r, after);
        for (const baud of name || e.passthrough !== undefined ? [] : RX_BAUDS_OTHER) {
          const other = await within(probeReceiver(e.port, baud, 2), 6000);
          if (other) return this.receiverFound(r, other.version, baud);
        }
        throw new Error(
          name
            ? `It says it is ${name}, but its bootloader did not answer: power it off, hold its boot button while powering it on, then Identify.`
            : "Nothing answered. If it is a receiver with a firmware before 2.0, switch its Tx off: linked, it may take everything as data. Or hold its boot button while powering it on, then Identify. Check that the adapter's TX goes to its RX and RX to its TX.",
        );
      } finally {
        r.checking = false;
      }
    });
  }

  // to its ROM bootloader by the way it takes, one session open, and what its flash holds: back up and flash need it
  async connect(): Promise<void> {
    const r = this.selected;
    if (!r) return;
    this.log = [];
    this.progress = 0;
    await this.run(() => this.toRom(r));
  }

  private async toRom(r: Radio): Promise<void> {
    await this.release();
    const e = r.entry;
    closedFc(e);
    let romBaud = 115200;
    if (app.connected && app.portKey === e.key) {
      this.cb().log('asking it to restart into its bootloader');
      await app.handOverForFlash();
    } else if (!e.nativeUsb) {
      if (byCommand(r.found)) {
        this.cb().log('asking it to restart into its bootloader');
        await this.txToBootloader(e);
      } else if (byMavlink(r.found)) {
        this.cb().log('asking it to restart into its bootloader');
        if (!(await receiverToBootloader(e.port, r.found?.baud ?? RX_BAUD))) throw new Error('The receiver stopped answering. Power it off and on, then Identify.');
      } else {
        const rom = await this.romRate(e.port);
        if (!rom) throw new Error('It is not in its bootloader: Identify it first, or hold its boot button while powering it on.');
        romBaud = rom;
      }
    }
    await this.openRom(r, romBaud);
  }

  // the ground radio the app is connected to, all in one go: only its application, its settings stay. Throws when it did
  // not get it; it then runs the one before. The image is there already: the network may be gone by now
  async updateGround(info: FirmwareInfo, image: Uint8Array): Promise<void> {
    await this.scan();
    const r = this.list.find((x) => x.entry.key === app.portKey);
    if (!r || this.busy) throw new Error(r ? 'the Firmware page is busy with another radio' : 'its port is gone');
    this.key = r.entry.key;
    this.pick();
    let failed: unknown;
    await this.run(async () => {
      try {
        await this.toRom(r);
        if (!app.manifest || chooseEnv(app.manifest, 'Tx', r.found?.family ?? '', r.found?.name) !== info.env) throw new Error(`its flash says it is another board, ${r.found?.name ?? 'an unknown one'}`);
        await this.write(r, info, '', image);
      } catch (e) {
        failed = e;
        const s = this.session;
        await within(Promise.resolve(s?.close(true)), 5000); // back to what it runs
        this.session = undefined;
        this.inRom = false;
      }
    });
    if (failed) throw failed;
  }

  // a flight controller made a pipe to the UART of its radio; it forwards until it is powered off and on
  async passthrough(uart: number): Promise<void> {
    const r = this.selected;
    if (!r) return;
    this.log = [];
    await this.run(async () => {
      this.cb().log(`asking the flight controller to forward UART${uart} at 115200, by its CLI; nothing is saved`);
      const how = await openPassthrough(r.entry.key, r.entry.port, uart);
      this.cb().log(how === 'already' ? 'it forwards already: a radio talks through it' : 'it forwards now, until it is powered off and on');
      const entry = (await this.ports()).find((p) => p.key === r.entry.key);
      if (entry) r.entry = entry;
    });
  }

  // out of its bootloader without flashing: its firmware starts again where the chip allows it without a power cycle
  async restart(): Promise<void> {
    const s = this.session;
    if (!s) return;
    await this.run(async () => {
      this.session = undefined;
      this.inRom = false;
      this.chip = '';
      this.family = '';
      const started = await s.close(true);
      this.cb().log(started ? 'it runs its firmware again' : 'power it off and on to start its firmware');
    });
  }

  private async openRom(r: Radio, romBaud: number): Promise<void> {
    const e = r.entry;
    const native = e.nativeUsb;
    this.cb().log(native ? 'resetting it into its bootloader over USB' : `in its bootloader at ${romBaud} baud, connecting`);
    try {
      this.session = await RomSession.open(e.port, native, this.cb(), romBaud).catch(async (err: unknown) => {
        // a chip brought back in step after a cut write missed the first attempt and took the second (measured)
        this.cb().log(`${err instanceof Error ? err.message : String(err)}: once more`);
        if (!native) await within(romAnswers(e.port, romBaud), 3000);
        return RomSession.open(e.port, native, this.cb(), romBaud);
      });
    } catch (err) {
      this.cb().log(err instanceof Error ? err.message : String(err));
      throw new Error(
        native
          ? 'It did not come up in its bootloader. Unplug it, hold its boot button while plugging it back in, then Connect.'
          : 'It did not come up in its bootloader. Power it off, hold its boot button while powering it on, then Connect.',
      );
    }
    this.inRom = true;
    this.chip = this.session.chip;
    this.family = this.session.chipName;
    this.cb().log(`${this.chip}, ${this.session.flashSize / 1048576} MB of flash (id ${this.session.flashId.toString(16)}); reading its firmware`);
    let found: Awaited<ReturnType<RomSession['identify']>>;
    try {
      found = await this.session.identify(this.cb());
    } catch (err) {
      await this.release(); // half open is worse than closed: back up and flash would act on what could not be read
      throw new Error(`Its flash could not be read (${err instanceof Error ? err.message : String(err)}). Power it off, hold its boot button while powering it on, then Identify.`);
    }
    this.logRetries(this.session);
    r.found = found ? { ...found, how: 'flash' } : r.found?.how === 'bl' ? r.found : { how: 'rom' };
    if (found?.family === 'TetherLRS' && found.role === 'Rx') rememberRx(e, found.name);
    this.progress = 0;
    this.pick();
  }

  // how often the link spoiled something, then reset for the next job
  private logRetries(s: RomSession): void {
    if (s.retries) this.cb().log(`${s.retries} time${s.retries > 1 ? 's' : ''} it arrived spoiled and was done again: the adapter or its wires lose bytes`);
    s.retries = 0;
  }

  // the rate its ROM answers at: 115200, or 420000 when an ExpressLRS "bl" reached it first. The Device page's "+++" at
  // the other rates can have reached it too (measured on an ESP32-C3): those last, they are noise to a radio that runs
  private async romRate(port: SerialPort, every = true): Promise<number | undefined> {
    for (const baud of every ? [115200, 420000, ...RX_BAUDS_OTHER] : [115200, 420000]) if (await within(romAnswers(port, baud), 3000)) return baud;
    return undefined;
  }

  private async txToBootloader(e: PortEntry): Promise<void> {
    const link = new DeviceLink(e.port);
    await link.open(e.known?.baud ?? 115200);
    try {
      const tx = new TxSession(link);
      if (!(await tx.enterCommandMode())) throw new Error('The Tx did not answer. Refresh and try again.');
      await tx.systemBoot();
    } finally {
      await link.close();
    }
  }

  async backup(): Promise<Uint8Array | undefined> {
    const s = this.session;
    if (!s) return undefined;
    let data: Uint8Array | undefined;
    this.progress = 0;
    await this.run(async () => {
      this.cb().log(`reading all ${s.flashSize / 1048576} MB`);
      data = await s.backup(this.cb());
      this.cb().log('backup read, every piece checked by MD5');
      this.logRetries(s);
    });
    return data;
  }

  // from 2.0 on it says its version, so it is TetherLRS; which board it is only its flash says
  private receiverFound(r: Radio, version?: number, baud?: number): void {
    rememberRx(r.entry, r.entry.receiver?.name);
    r.found = version ? { family: 'TetherLRS', role: 'Rx', name: r.entry.receiver?.name, version: versionText(version), how: 'mavlink', baud } : { role: 'Rx', how: 'mavlink', baud };
    this.cb().log(`a TetherLRS ${version ? versionText(version) : 'or mLRS'} receiver${baud ? ` at ${baud} baud` : ''}: it keeps running, Connect reads which`);
    this.pick();
  }

  // the version that answers on the port, "an older version" from a receiver before 2.0
  private async runs(r: Radio): Promise<string | undefined> {
    const e = r.entry;
    if (this.role === 'Tx') {
      const tx = await within(identifyTx(e.port, e.known?.baud), 12000);
      return tx && (tx.txVersion ?? 'an older version');
    }
    for (const baud of new Set([r.found?.baud ?? RX_BAUD, RX_BAUD])) {
      const rx = await within(probeReceiver(e.port, baud), 8000);
      if (rx) return rx.version ? versionText(rx.version) : 'an older version';
    }
    return undefined;
  }

  // what answers once it is written: the new firmware, or the one before if the new one did not start
  private async comesBack(r: Radio, version: string, waitMs: number): Promise<void> {
    const e = r.entry;
    if (e.nativeUsb) return; // its USB comes back as a new port
    await new Promise((done) => setTimeout(done, waitMs));
    this.cb().log('asking whether it runs');
    let runs = await this.runs(r);
    if (!runs) {
      // one that hangs is restarted after 5 s, and then the boot loader takes the one before
      this.cb().log('no answer yet: asking once more');
      await new Promise((done) => setTimeout(done, 4000));
      runs = await this.runs(r);
    }
    // a receiver says the numbers alone, without -dev
    if (runs && (runs === version || runs === version.replace(/-.*/, ''))) return this.cb().log(`it runs ${version}`);
    if (runs) {
      r.found = { ...r.found, how: this.role === 'Rx' ? 'mavlink' : 'cli', version: runs };
      throw new Error(`The new firmware did not start, and the radio went back by itself to the one before: it runs ${runs}, with its settings as they were.`);
    }
    this.cb().log('still no answer: power it off and on, an ESP32 whose new firmware does not start goes back to the one before');
  }

  // TetherLRS onto it; over TetherLRS in the same role only the application, so its settings stay, and its bind phrase
  // too unless a new one was typed
  async flash(): Promise<void> {
    const r = this.selected;
    const info = app.manifest?.[this.env];
    if (!r || !this.session || !info) return;
    await this.run(() => this.write(r, info, this.phrase));
  }

  private async write(r: Radio, info: FirmwareInfo, phrase: string, application?: Uint8Array): Promise<void> {
    const s = this.session!;
    this.progress = 0;
    const update = r.found?.family === 'TetherLRS' && r.found.role === this.role;
    const keeps = update && keepsSettings(r.found?.version, info.version);
    let image = update ? application : undefined;
    if (!image) {
      this.cb().log(`downloading ${info.env} ${info.version}`);
      image = await loadImage(app.firmwareBase, info, !update);
    }
    if (phrase) {
      const esp8266 = info.chip === 'esp8266'; // its application sits behind the boot loader in either file
      await writeBindPhrase(image, esp8266 ? 0x1000 : update ? 0 : info.app_offset, !esp8266, phrase, randomStamp(), this.linkKey ? keyBytes(this.linkKey) : undefined, this.role === 'Rx' ? this.rxSlot : undefined, this.role === 'Rx' ? this.rxCount : undefined);
      this.cb().log(`bind phrase${this.linkKey ? ' and link key' : ''} written into the image: it takes ${this.linkKey ? 'them' : 'it'} when it starts`);
    } else if (!keeps) {
      throw new Error('Type the bind phrase first: the same on the ground radio and on the receiver.');
    }
    this.cb().log(
      keeps
        ? `writing the application, the settings stay${phrase ? ' but the bind phrase' : ''}`
        : update
          ? `writing the application; the settings of ${r.found?.version ?? 'the firmware on it'} do not carry over, it starts from the defaults`
          : 'writing the whole image',
    );
    let copies = false;
    if (update) copies = await s.update(image, info.app_offset, this.cb());
    else await s.write(image, 0, this.cb());
    this.logRetries(s);
    const started = await s.close(true);
    this.session = undefined;
    this.inRom = false;
    // what the Device page shows for this port; an update keeps the Tx's serial rate, a new one starts at 115200
    if (this.role === 'Tx') rememberTx(r.entry, info.device ?? info.env, keeps ? (r.entry.known?.baud ?? 115200) : 115200);
    else rememberRx(r.entry, info.device);
    this.cb().log(
      !started
        ? 'done: power it off and on to start TetherLRS'
        : copies
          ? 'written: the radio puts it in place itself now, about 15 seconds in which it must stay powered'
          : 'done, it starts TetherLRS',
    );
    r.found = { family: 'TetherLRS', role: this.role, name: info.device, version: info.version, how: 'flashed', baud: keeps ? r.found?.baud : undefined };
    if (started) await this.comesBack(r, info.version, copies ? 15000 : 2000);
  }

  // a file of the user's onto the radio: a backup of all its flash, or ExpressLRS, mLRS or another image
  async writeFile(data: Uint8Array, address: number): Promise<void> {
    const r = this.selected;
    const s = this.session;
    if (!r || !s) return;
    this.progress = 0;
    await this.run(async () => {
      if (address !== 0 && s.chipName === 'ESP8266') {
        throw new Error('An ESP8266 or ESP8285 keeps its application right behind its boot loader: write a whole image, from the start.');
      }
      if (address + data.length > s.flashSize) {
        throw new Error(`The file has ${data.length} bytes: from 0x${address.toString(16)} they do not fit in its ${s.flashSize / 1048576} MB.`);
      }
      this.cb().log(`writing ${data.length} bytes${address ? '' : ' from the start of its flash'}`);
      if (address) await s.update(data, address, this.cb()); // at a fixed address the other slot could stay in charge
      else await s.write(data, 0, this.cb());
      this.logRetries(s);
      const started = await s.close(true);
      this.session = undefined;
      this.inRom = false;
      this.chip = '';
      this.family = '';
      forget(r.entry); // what runs there now is not known: Identify tells
      r.found = undefined;
      this.cb().log(started ? 'done, it starts what was written' : 'done: power it off and on to start it');
    });
  }

  setRole(role: 'Tx' | 'Rx'): void {
    this.role = role;
    this.pickEnv();
  }

  // the role it has now, and the firmware for it
  private pick(): void {
    const f = this.selected?.found;
    if (f?.role) this.role = f.role;
    this.pickEnv();
  }

  pickEnv(): void {
    if (!app.manifest) return;
    const f = this.selected?.found;
    if (!f?.family) {
      this.env = ''; // nothing known of this radio yet: Identify chooses, never the board of the radio picked before
      return;
    }
    const chosen = chooseEnv(app.manifest, this.role, f.family, f.name);
    const other = this.env ? `${this.role.toLowerCase()}-${this.env.slice(3)}` : ''; // the same board in the other role
    this.env = chosen ?? (app.manifest[other] ? other : '');
  }

  // leaving the radio in its bootloader: the session goes, the radio stays there until it is powered off and on
  async release(): Promise<void> {
    const s = this.session;
    this.session = undefined;
    this.inRom = false;
    this.chip = '';
    this.family = '';
    if (s) await s.close(false);
  }
}

export const radios = new Radios();
