import { AnteikuError } from "./errors.js";
import { packets, WireReader, WireWriter } from "./wire.js";

// WebTransport for rooms in a browser: one stream for what must arrive, datagrams for the state and the pings
// A packet on the stream starts with its length as a varint of QUIC

const maxDatagram = 1000; // Bytes of a packet of the room that go as a datagram, a bigger one takes the stream

export type WebTransportInfo = { port: number; certificateHash: string | null };

export type WebTransportEvents = { packet(bytes: Uint8Array): void; lost(): void };

type Waiting = { resolve: (body: unknown) => void; reject: (error: AnteikuError) => void };

export type WebTransportPipe = {
  say(type: string, data?: unknown): Promise<unknown>;
  input(data: unknown): void;
  pong(time: number): void;
  ack(seq: number): void;
  close(): void;
};

export function webTransportAvailable(): boolean {
  return typeof WebTransport !== "undefined";
}

function quicVarint(value: number): Uint8Array {
  if (value < 0x40) {
    return Uint8Array.of(value);
  }

  if (value < 0x4000) {
    return Uint8Array.of(0x40 | (value >> 8), value & 0xff);
  }

  return Uint8Array.of(0x80 | ((value >>> 24) & 0x3f), (value >>> 16) & 0xff, (value >>> 8) & 0xff, value & 0xff);
}

function concat(first: Uint8Array, second: Uint8Array): Uint8Array<ArrayBuffer> {
  const joined = new Uint8Array(first.length + second.length);

  joined.set(first);
  joined.set(second, first.length);
  return joined;
}

function hexBytes(hex: string): Uint8Array<ArrayBuffer> {
  const bytes = new Uint8Array(hex.length / 2);

  for (let index = 0; index < bytes.length; index++) {
    bytes[index] = parseInt(hex.slice(index * 2, index * 2 + 2), 16);
  }

  return bytes;
}

// Open a session to the room, the hash of the certificate is pinned only for one the server says a browser can pin
export async function openWebTransport(url: string, info: WebTransportInfo, events: WebTransportEvents, timeoutMs: number): Promise<WebTransportPipe> {
  const options: WebTransportOptions = info.certificateHash ? { serverCertificateHashes: [{ algorithm: "sha-256", value: hexBytes(info.certificateHash) }] } : {};
  const transport = new WebTransport(url, options);
  let timer: ReturnType<typeof setTimeout> | undefined;

  try {
    await Promise.race([
      transport.ready,
      new Promise((_, reject) => {
        timer = setTimeout(() => reject(new AnteikuError("timeout")), timeoutMs);
      }),
    ]);
  } catch (error) {
    transport.close();
    throw error instanceof AnteikuError ? error : new AnteikuError("network_error");
  } finally {
    clearTimeout(timer);
  }

  const stream = await transport.createBidirectionalStream();
  const writer = stream.writable.getWriter();
  const datagrams = transport.datagrams.writable.getWriter();
  const waiting = new Map<number, Waiting>();
  let nextId = 0;
  let open = true;

  const lost = () => {
    if (!open) {
      return;
    }

    open = false;

    for (const entry of waiting.values()) {
      entry.reject(new AnteikuError("network_error"));
    }

    waiting.clear();
    events.lost();
  };

  const take = (bytes: Uint8Array) => {
    if (bytes[0] !== packets.reply) {
      events.packet(bytes);
      return;
    }

    const reader = new WireReader(bytes);

    reader.byte();

    const id = reader.varint();
    const status = reader.varint();
    const body = (reader.value() ?? {}) as { error?: string };
    const entry = waiting.get(id);

    waiting.delete(id);

    if (status >= 400) {
      entry?.reject(new AnteikuError(body.error ?? "room_error", status));
    } else {
      entry?.resolve(body);
    }
  };

  // The stream brings packets that may be cut anywhere, a packet is whole when its length is there
  void (async () => {
    const reader = stream.readable.getReader();
    let pending = new Uint8Array(0);

    try {
      for (;;) {
        const { value, done } = await reader.read();

        if (done) {
          break;
        }

        pending = concat(pending, value);

        for (;;) {
          if (pending.length === 0) {
            break;
          }

          const size = 1 << (pending[0]! >> 6);

          if (pending.length < size) {
            break;
          }

          let length = pending[0]! & 0x3f;

          for (let index = 1; index < size; index++) {
            length = length * 256 + pending[index]!;
          }

          if (pending.length < size + length) {
            break;
          }

          take(pending.slice(size, size + length));
          pending = pending.slice(size + length);
        }
      }
    } catch {
      // The session ended
    }

    lost();
  })();

  void (async () => {
    const reader = transport.datagrams.readable.getReader();

    try {
      for (;;) {
        const { value, done } = await reader.read();

        if (done) {
          break;
        }

        take(value);
      }
    } catch {
      // The session ended
    }
  })();

  transport.closed.then(lost, lost);

  const onStream = (packet: Uint8Array) => {
    if (open) {
      void writer.write(concat(quicVarint(packet.length), packet)).catch(lost);
    }
  };

  // A lost datagram is fine for these, the next one says the same or more
  const onDatagram = (packet: Uint8Array<ArrayBuffer>) => {
    if (!open) {
      return;
    }

    if (packet.length > maxDatagram) {
      onStream(packet);
      return;
    }

    void datagrams.write(packet).catch(() => {});
  };

  return {
    say(type, data) {
      if (!open) {
        return Promise.reject(new AnteikuError("room_not_found"));
      }

      const id = ++nextId;

      return new Promise((resolve, reject) => {
        waiting.set(id, { resolve, reject });
        onStream(new WireWriter().byte(packets.call).varint(id).text(type).value(data).bytes());
      });
    },
    input: (data) => onDatagram(new WireWriter().byte(packets.input).value(data).bytes()),
    pong: (time) => onDatagram(new WireWriter().byte(packets.pong).f64(time).bytes()),
    ack: (seq) => onDatagram(new WireWriter().byte(packets.ack).varint(seq).bytes()),
    close() {
      open = false;
      transport.close();
    },
  };
}
