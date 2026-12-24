// For the tests: a TetherLRS receiver on its serial port, as the tool talks to it
import { RXCLI_CMD, x25 } from '$lib/firmware/mavlink';

// a receiver behind a port: its COMMAND_ACKs to the questions, from 2.0 on to the one for its version too
export class ReceiverPort {
  readable: ReadableStream<Uint8Array> | null = null;
  writable: WritableStream<Uint8Array> | null = null;
  asked: number[] = [];
  other = 0; // writes that are no question
  constructor(private version?: number) {}
  async open() {
    let out: ReadableStreamDefaultController<Uint8Array>;
    this.readable = new ReadableStream<Uint8Array>({ start: (c) => void (out = c) });
    this.writable = new WritableStream<Uint8Array>({
      write: (f) => {
        const v = new DataView(f.buffer, f.byteOffset);
        if (f[0] !== 0xfd || f.length !== 45) {
          if (f.some((b) => b)) this.other++; // zeros only end what a parser holds
          return;
        }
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
