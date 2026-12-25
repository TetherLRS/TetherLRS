// How the parameters the firmware lists are shown: readable names, a line of help, and which ones stay hidden.

import { MODES, type Param } from './device/cli-parse';

export interface ParamMeta {
  label: string;
  help?: string;
  experimental?: boolean; // built and checked on the PC only, never flown nor run on two boards
}

export const SECTIONS = [
  { id: 'link', title: 'Radio link', help: 'Changing these restarts the Tx and the receiver.' },
  { id: 'ground', title: 'Ground radio (Tx)' },
  { id: 'air', title: 'Receiver (Rx)', help: 'Read from the receiver while it is connected.' },
  { id: 'advanced', title: 'Advanced', help: 'Several receivers on one ground radio, custom plans, the link key, tests.' },
] as const;

const ADVANCED = new Set(['Radio Scheme', 'Rx Count', 'RF Band 2', 'Rx Downlink', 'Rx Ser Out2', 'Rx Ser Baudrate2', 'Rx Test', 'Rx Slot']);

// what a cycle carries each way, for one radio and one receiver, and its length in ms: kB/s, by the firmware's index.
// With nothing to send the other way it is up to twice that, where the frames can be longer
const MODE_CYCLES = [[118, 6], [101, 9], [101, 11], [82, 20], [82, 20], [82, 32], [82, 53], [82, 53], [82, 55], [82, 60], [82, 120], [82, 560]];

// MAVLink telemetry on its way is 35 to 38 % of what it was, measured on recordings of real autopilots: that much more fits
const TELEMETRY = 2.7;

// an option as the list shows it: the speeds with what they carry; a 1.0 radio has other names, and other speeds by them
export function choicesOf(name: string, list: { index: number; text: string }[]): { index: number; text: string }[] {
  if (name !== 'Mode') return list;
  return list.map((o) => {
    const c = o.text === MODES[o.index] ? MODE_CYCLES[o.index] : undefined;
    if (!c) return o;
    const raw = c[0] / c[1];
    const telemetry = raw * TELEMETRY;
    return { ...o, text: `${o.text} · ${raw.toFixed(1)} kB/s, telemetry ${telemetry.toFixed(telemetry < 10 ? 1 : 0)}` };
  });
}

export type SectionId = (typeof SECTIONS)[number]['id'];

const META: Record<string, ParamMeta> = {
  'Bind Phrase': { label: 'Bind phrase', help: 'Six characters, the same on both radios. SiK programs set it as NETID: sik025 is NETID 25.' },
  Mode: {
    label: 'Speed',
    help: 'Auto starts at Long, speeds up while the signal has margin to spare and slows down before it runs out; each change pauses the data for a few tenths of a second at most, and the Device page shows the speed in use. The first number is what goes over the air each way. MAVLink telemetry is compressed to about a third, so more of it gets through: the second number, when the serial ports are fast enough (115200 baud carry 11.5 kB/s). A fixed speed never pauses: faster carries more data, slower reaches further. Long+ and XLong use narrow channels, for custom plans below 1 GHz.',
  },
  'RF Band': {
    label: 'Band',
    help: '915 or 868 MHz + 2.4 GHz: both at once, on boards whose two radios run them. Every frame goes out on both bands and one of the two is enough, so a disturbed band or a lost antenna costs nothing. A receiver with one of the bands takes the link there when it binds.',
  },
  'RF Ortho': { label: 'Orthogonal hopping', help: 'Lets three links share the band without colliding.' },
  Privacy: {
    label: 'Encryption',
    help: 'Signed: anyone can read the data, but not forge or change it. Light, strong and max encrypt it too, with 4, 8 or 16 bytes in each frame to prove who sent it. With any of them the order of the channels is a secret as well, so the link is hard to follow and to disturb. It needs a key that the bind phrase alone does not give: bind the radios once, or give both the same link key.',
  },
  Region: {
    label: 'Region',
    help: 'EU follows the European rules: listen before talk, on-time limits per channel, power caps. Free sets no limits: the local rules are up to you. Custom runs the plan set under Advanced.',
  },
  'Dyn Power': {
    label: 'Dynamic power',
    help: 'Both radios turn their power down while the link is strong, never above the transmit power set for each, and back up at once when it weakens.',
  },
  'Tx Power': { label: 'Transmit power' },
  'Tx Diversity': { label: 'Antennas' },
  'Tx Ser Port': { label: 'Serial port' },
  'Tx Ser Baudrate': { label: 'Serial baud rate', help: 'Towards the ground station program. Auto finds the program\'s own speed, from what it sends: QGroundControl connects by itself. A program that only listens needs 115200.' },
  'Tx Snd RadioStat': { label: 'RADIO_STATUS to the GCS' },
  'Tx Mav Component': { label: 'MAVLink component' },
  'Tx Ser Port2': { label: 'Second serial port' },
  'Tx Ser Baudrate2': { label: 'Second serial baud rate' },
  'Tx Buzzer': { label: 'Buzzer' },
  'Tx Downlink': {
    label: 'Receivers transmit',
    help: 'Off: the receiver stays silent, data goes only from the ground to it (corrections, commands). No telemetry, no link quality on the ground, and the receiver cannot be read or changed until it is back on, which takes effect at once. Receivers without TetherLRS ignore it.',
  },
  'Rx Power': { label: 'Transmit power' },
  'Rx Diversity': { label: 'Antennas' },
  'Rx Ser Port': { label: 'Serial port' },
  'Rx Ser Baudrate': { label: 'Serial baud rate', help: 'Towards the flight controller. 115200 is enough for most: a faster one helps where the link carries more than 11 kB/s.' },
  'Rx Ser Link Mode': { label: 'Serial protocol', help: 'Transparent passes any data. The MAVLink modes tell the autopilot how fast it may send. All of them compress; what goes to several receivers is shorter with mavlinkX.' },
  'Rx Mav System ID': { label: 'MAVLink system ID' },
  'Rx Snd RadioStat': { label: 'RADIO_STATUS to the autopilot', help: 'What the autopilot slows its telemetry by when the link is full, in the MAVLink modes. Auto uses the way of the autopilot it hears: PX4 has its own, every other gets ArduPilot\'s. Off sends none.' },
  'Radio Scheme': {
    label: 'Radio scheme', experimental: true,
    help: 'With two radios on both ends: dual bonded runs two lanes for twice the data and falls back to one frame on both radios while a channel is poor; dual redundant always sends every frame on two channels; single keeps the second radio for receiving only. Auto is bonded when the pair can. In the EU on 868 MHz one radio sends whatever the scheme: the on-time limits there are used up by one.',
  },
  'Rx Count': {
    label: 'Receivers', experimental: true,
    help: 'How many this ground radio serves: each answers in its own slot of the cycle, which grows by a slot for every receiver beyond the first. More than one takes Speed off Auto, which works with a single receiver. A bind gives the receiver this count, and one started from a card of the Device page the slot too (a plain bind keeps the slot it has); without binding, set both on the Firmware page when flashing it. The Device page has a card for each.',
  },
  'RF Band 2': {
    label: 'Second band', experimental: true,
    help: 'With Speed on Auto, on radios that run both bands (LR1121, LR2021): the link may move to this band when it is faster for the margin there, and back. It is a band above RF Band: the link starts on RF Band, which reaches further, and both radios go back there without a link. One receiver only; not with a custom plan or orthogonal hopping. It shows once Speed on Auto is saved.',
  },
  'Rx Slot': {
    label: 'Reply slot',
    help: 'Which slot of the cycle this receiver answers in, 0 up to Receivers minus one. Two receivers in one slot collide; one beyond the count stays silent.',
  },
  'Rx Downlink': {
    label: 'Receiver transmits',
    help: 'Off keeps this receiver silent: a second receiver beside the one that answers, both hearing the same Tx. It cannot be read or changed over the air then.',
  },
  'Rx Ser Out2': {
    label: 'Second serial output',
    help: 'A second TX pin carrying the same data as the serial port: on the port\'s own RX pin (which then reads nothing, transparent mode only), or on the board\'s second serial pad.',
  },
  'Rx Ser Baudrate2': { label: 'Second output baud rate' },
  'Rx Test': { label: 'Test', help: 'Loopback sends what came down back up instead of out of the serial port: the loopback test on the Link page uses it.' },
  'Rx Mav Coalesce': {
    label: 'Freshest telemetry',
    help: 'MAVLink modes. Auto drops nothing while the link keeps up; when it falls behind, an older copy of attitude, position and other state messages still waiting gives way to the newer one, and GCS link statistics count it as lost. Parameters, missions and messages are never dropped. Off delivers every message, however late.',
  },
};

export function paramMeta(name: string): ParamMeta {
  return META[name] ?? { label: name.replace(/^(Tx|Rx) /, '') };
}

// also those the hardware allows one value for: nothing to choose
export function paramHidden(p: Param): boolean {
  return p.unavailable || p.unchangeable;
}

export function paramSection(name: string): SectionId {
  if (ADVANCED.has(name)) return 'advanced';
  if (name.startsWith('Tx ')) return 'ground';
  if (name.startsWith('Rx ')) return 'air';
  return 'link';
}
