import { describe, expect, it } from 'vitest';
import { commandLong, findAcks, HEARTBEAT, probeReceiver, RADIO_STATUS, radioMessages, RXCLI_ANSWER, RXCLI_CMD, rxCliUnlock, versionText, x25 } from './mavlink';

// a receiver behind a port: its COMMAND_ACKs to the questions, from 2.0 on to the one for its version too
class ReceiverPort {
  readable: ReadableStream<Uint8Array> | null = null;
  writable: WritableStream<Uint8Array> | null = null;
  asked: number[] = [];
  constructor(private version?: number) {}
  async open() {
    let out: ReadableStreamDefaultController<Uint8Array>;
    this.readable = new ReadableStream<Uint8Array>({ start: (c) => void (out = c) });
    this.writable = new WritableStream<Uint8Array>({
      write: (f) => {
        const v = new DataView(f.buffer, f.byteOffset);
        if (f[0] !== 0xfd || f.length !== 45) return;
        const command = v.getUint16(38, true);
        this.asked.push(command);
        if (command === 246) out.enqueue(ack(command, 1234322));
        if (command === RXCLI_CMD && v.getFloat32(22, true) === 86 && this.version) out.enqueue(ack(command, this.version));
      },
    });
  }
  async close() {
    this.readable = this.writable = null;
  }
}

function ack(command: number, param2: number): Uint8Array {
  const p = new Uint8Array(10);
  const v = new DataView(p.buffer);
  v.setUint16(0, command, true);
  v.setInt32(4, param2, true);
  const body = new Uint8Array([p.length, 0, 0, 0, 51, 68, 77, 0, 0, ...p]);
  const crc = x25(new Uint8Array([143]), x25(body));
  return new Uint8Array([0xfd, ...body, crc & 0xff, crc >> 8]);
}

const hex = (b: Uint8Array) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');

describe('MAVLink to the receiver', () => {
  it('the X.25 check value', () => {
    expect(x25(new TextEncoder().encode('123456789'))).toBe(0x6f91);
  });

  it('COMMAND_LONG as the bench script sent it, which the Flywoo receiver accepted', () => {
    expect(hex(commandLong(0, 1))).toBe('fd21000000ffbe4c000000000000000000000000404000008842000000000000000088ac9649f6003344013c14');
  });

  it('a COMMAND_ACK is found in a stream, a broken one is not', () => {
    // COMMAND_ACK 246, result 0, progress 1, result_param2 1234322, as the Flywoo receiver answered
    const p = new Uint8Array(10);
    const v = new DataView(p.buffer);
    v.setUint16(0, 246, true);
    v.setUint8(3, 1);
    v.setInt32(4, 1234322, true);
    const hdr = new Uint8Array([p.length, 0, 0, 7, 51, 68, 77, 0, 0]);
    const body = new Uint8Array([...hdr, ...p]);
    const crc = x25(new Uint8Array([143]), x25(body));
    const frame = new Uint8Array([0xfd, ...body, crc & 0xff, crc >> 8]);
    const stream = new Uint8Array([1, 2, 0xfd, 3, ...frame, 9]);
    expect(findAcks(stream)).toEqual([{ command: 246, result: 0, progress: 1, param2: 1234322 }]);
    const broken = frame.slice();
    broken[12] ^= 1;
    expect(findAcks(broken)).toEqual([]);
  });

  it("the unlock of a receiver's settings session: COMMAND_LONG 31010, TLRS and the magic, to the radio", () => {
    const f = rxCliUnlock(3);
    expect(f[0]).toBe(0xfd);
    expect(f[7] | (f[8] << 8) | (f[9] << 16)).toBe(76);
    const v = new DataView(f.buffer, 10, 33);
    expect([0, 1, 2, 3, 6].map((i) => v.getFloat32(i * 4, true))).toEqual([84, 76, 82, 83, 1234321]);
    expect(v.getUint16(28, true)).toBe(RXCLI_CMD);
    expect([v.getUint8(30), v.getUint8(31)]).toEqual([51, 68]);
    const crc = x25(new Uint8Array([152]), x25(f.subarray(1, 43)));
    expect([f[43], f[44]]).toEqual([crc & 0xff, crc >> 8]);
    // its answer is found like any COMMAND_ACK
    const p = new Uint8Array(10);
    const d = new DataView(p.buffer);
    d.setUint16(0, RXCLI_CMD, true);
    d.setInt32(4, RXCLI_ANSWER, true);
    const body = new Uint8Array([p.length, 0, 0, 0, 51, 68, 77, 0, 0, ...p]);
    const c = x25(new Uint8Array([143]), x25(body));
    expect(findAcks(new Uint8Array([0xfd, ...body, c & 0xff, c >> 8]))).toEqual([{ command: RXCLI_CMD, result: 0, progress: 0, param2: RXCLI_ANSWER }]);
  });

  it('a receiver says its version from 2.0 on, one before 2.0 stays a TetherLRS or mLRS receiver', async () => {
    const now = new ReceiverPort(20001);
    const before = new ReceiverPort();
    const [a, b] = await Promise.all([now, before].map((p) => probeReceiver(p as unknown as SerialPort, 115200)));
    expect(a).toEqual({ esp: true, version: 20001 });
    expect(b).toEqual({ esp: true, version: undefined });
    expect(before.asked).toEqual([246, RXCLI_CMD]); // nothing that restarts it
    expect([20000, 20001, 21000, 101215].map(versionText)).toEqual(['v2.0', 'v2.0.1', 'v2.10', 'v10.12.15']);
  }, 10000);

  it('a Tx and a receiver told apart by what they send on their own', () => {
    const bytes = (s: string) => new Uint8Array(s.split(' ').map((x) => parseInt(x, 16)));
    // as caught on the bench: the Flywoo Tx's HEARTBEAT, the DAKEFPV 2.4 receiver's RADIO_STATUS
    const heartbeat = bytes('fd 09 00 00 3a 33 44 00 00 00 00 00 00 00 00 08 80 04 03 b7 aa');
    const status = bytes('fd 09 00 00 2d 33 44 6d 00 00 00 00 00 00 12 ff 64 0d ff 6b 01');
    expect(radioMessages(new Uint8Array([0x33, 0xfd, ...heartbeat, 0x44]))).toEqual([HEARTBEAT]);
    expect(radioMessages(new Uint8Array([...status, ...status.subarray(0, 9)]))).toEqual([RADIO_STATUS]);
    const broken = status.slice();
    broken[15] ^= 1;
    expect(radioMessages(broken)).toEqual([]);
  });
});
