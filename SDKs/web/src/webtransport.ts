import { AnsekaiError } from "./errors.js";
import { request, type HttpOptions } from "./http.js";
import { pieces, toAnswer, type Answer, type Call, type FileHead, type FileMove, type FileReply, type LiveEvents, type Transport } from "./transport.js";
import { packets, WireReader, WireWriter } from "./wire.js";

// WebTransport for rooms in a browser: one stream for what must arrive, datagrams for the state and the pings
// A packet on the stream starts with its length as a varint of QUIC

const maxDatagram = 1000; // Bytes of a packet of the room that go as a datagram, a bigger one takes the stream

export type WebTransportInfo = { port: number; certificateHash: string | null };

export type WebTransportEvents = { packet(bytes: Uint8Array): void; lost(): void };

type Waiting = { resolve: (body: unknown) => void; reject: (error: AnsekaiError) => void };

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

// A session that is ready in time, the hash of the certificate is pinned only for one the server says a browser can pin
async function connect(url: string, info: WebTransportInfo, timeoutMs: number): Promise<WebTransport> {
  const options: WebTransportOptions = info.certificateHash ? { serverCertificateHashes: [{ algorithm: "sha-256", value: hexBytes(info.certificateHash) }] } : {};
  const transport = new WebTransport(url, options);
  let timer: ReturnType<typeof setTimeout> | undefined;

  try {
    await Promise.race([
      transport.ready,
      new Promise((_, reject) => {
        timer = setTimeout(() => reject(new AnsekaiError("timeout")), timeoutMs);
      }),
    ]);
  } catch (error) {
    transport.close();
    throw error instanceof AnsekaiError ? error : new AnsekaiError("network_error");
  } finally {
    clearTimeout(timer);
  }

  return transport;
}

// The stream brings packets that may be cut anywhere, a packet is whole when its length is there
async function readPackets(readable: ReadableStream<Uint8Array>, take: (packet: Uint8Array) => void): Promise<void> {
  const reader = readable.getReader();
  let pending = new Uint8Array(0);

  try {
    for (;;) {
      const { value, done } = await reader.read();

      if (done) {
        return;
      }

      pending = concat(pending, value);

      while (pending.length > 0) {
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
}

// Open a session to the room
export async function openWebTransport(url: string, info: WebTransportInfo, events: WebTransportEvents, timeoutMs: number): Promise<WebTransportPipe> {
  const transport = await connect(url, info, timeoutMs);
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
      entry.reject(new AnsekaiError("network_error"));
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
      entry?.reject(new AnsekaiError(body.error ?? "room_error", status));
    } else {
      entry?.resolve(body);
    }
  };

  void readPackets(stream.readable, take).then(lost);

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
        return Promise.reject(new AnsekaiError("room_not_found"));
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

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder();
const infos = new Map<string, Promise<WebTransportInfo | null>>();

type Pending = { resolve: (answer: Answer) => void; reject: (error: Error) => void; timer: ReturnType<typeof setTimeout> };

// The modules over WebTransport: the same JSON calls and changes as on the WebSocket, on one stream
class ModuleTransport implements Transport {
  readonly protocol = "webtransport";
  private readonly pending = new Map<number, Pending>();
  private events: LiveEvents | null = null;
  private nextId = 1;
  private open = true;

  constructor(
    private readonly session: WebTransport,
    private readonly writer: WritableStreamDefaultWriter<Uint8Array>,
    readable: ReadableStream<Uint8Array>,
    private readonly timeoutMs: number,
  ) {
    const lost = () => {
      if (this.open) {
        this.open = false;
        this.failAll();
        this.events?.lost();
      }
    };

    void readPackets(readable, (packet) => this.take(textDecoder.decode(packet))).then(lost);
    session.closed.then(lost, lost);
  }

  listen(events: LiveEvents | null) {
    this.events = events;
  }

  send(call: Call): Promise<Answer> {
    if (!this.open) {
      return Promise.reject(new AnsekaiError("network_error"));
    }

    const id = this.nextId++;
    const text = textEncoder.encode(JSON.stringify({ id, method: call.method, params: call.params ?? {}, token: call.token }));

    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new AnsekaiError("timeout"));
      }, this.timeoutMs);

      this.pending.set(id, { resolve, reject, timer });
      void this.writer.write(concat(quicVarint(text.length), text)).catch(() => this.close());
    });
  }

  // A file takes a stream of its own in the same session: a zero byte, its head, then its bytes, flow control of QUIC keeps the pace
  async file(head: FileHead, body: Blob | null, move: FileMove): Promise<FileReply> {
    if (!this.open) {
      throw new AnsekaiError("network_error");
    }

    const stream = await this.session.createBidirectionalStream();
    const writer = stream.writable.getWriter();
    const reader = stream.readable.getReader();
    const text = textEncoder.encode(JSON.stringify(head));
    const aborted = () => {
      void writer.abort().catch(() => {});
      void reader.cancel().catch(() => {});
    };

    move.signal?.addEventListener("abort", aborted, { once: true });

    try {
      await writer.write(concat(Uint8Array.of(0), concat(quicVarint(text.length), text)));

      if (body) {
        let sent = 0;

        for await (const piece of pieces(body, 64 * 1024)) {
          await writer.write(piece);
          sent += piece.length;
          move.onProgress?.(sent, body.size);
        }
      }

      await writer.close();

      // The answer is a head framed like a packet, then the bytes of a download until the end of the stream
      let pending = new Uint8Array(0);
      let reply: (Omit<FileReply, "bytes"> & { length?: number }) | null = null;
      const received: Uint8Array[] = [];
      let got = 0;

      for (;;) {
        const { value, done } = await reader.read();

        if (value) {
          if (reply) {
            received.push(value);
            got += value.length;
            move.onProgress?.(got, reply.length ?? 0);
          } else {
            pending = concat(pending, value);

            const size = pending.length > 0 ? 1 << (pending[0]! >> 6) : 1;

            if (pending.length >= size) {
              let length = pending[0]! & 0x3f;

              for (let index = 1; index < size; index++) {
                length = length * 256 + pending[index]!;
              }

              if (pending.length >= size + length) {
                reply = JSON.parse(textDecoder.decode(pending.slice(size, size + length))) as Omit<FileReply, "bytes"> & { length?: number };
                pending = pending.slice(size + length);
                received.push(pending);
                got = pending.length;
              }
            }
          }
        }

        if (done) {
          break;
        }
      }

      if (move.signal?.aborted) {
        throw new AnsekaiError("aborted");
      }

      if (!reply || got < (reply.length ?? 0)) {
        throw new AnsekaiError("network_error");
      }

      const bytes = new Uint8Array(got);
      let at = 0;

      for (const piece of received) {
        bytes.set(piece, at);
        at += piece.length;
      }

      return { status: reply.status, headers: reply.headers ?? {}, body: reply.body, bytes };
    } catch (error) {
      throw move.signal?.aborted ? new AnsekaiError("aborted") : error instanceof AnsekaiError ? error : new AnsekaiError("network_error");
    } finally {
      move.signal?.removeEventListener("abort", aborted);
    }
  }

  private take(text: string) {
    const message = JSON.parse(text) as { event?: string; id?: number; reply?: unknown };

    if (message.event) {
      this.events?.push(text);
      return;
    }

    const entry = this.pending.get(message.id ?? 0);

    if (!entry) {
      return;
    }

    clearTimeout(entry.timer);
    this.pending.delete(message.id ?? 0);

    try {
      entry.resolve(toAnswer(JSON.stringify(message.reply)));
    } catch (error) {
      entry.reject(error as Error);
    }
  }

  private failAll() {
    for (const entry of this.pending.values()) {
      clearTimeout(entry.timer);
      entry.reject(new AnsekaiError("network_error"));
    }

    this.pending.clear();
  }

  close() {
    this.open = false;
    this.failAll();
    this.session.close();
  }
}

// Where the server takes WebTransport, asked once for each server
function infoOf(http: HttpOptions): Promise<WebTransportInfo | null> {
  let info = infos.get(http.url);

  if (!info) {
    info = request<{ webtransport: WebTransportInfo | null }>(http, "/api/link/webtransport", { method: "GET" })
      .then((answer) => answer.webtransport)
      .catch(() => null);
    infos.set(http.url, info);
  }

  return info;
}

// The modules of a game over WebTransport, the key goes in the address like on the WebSocket
export async function openModules(http: HttpOptions, module: string): Promise<Transport> {
  const info = await infoOf(http);

  if (!info) {
    throw new AnsekaiError("network_error");
  }

  const query = new URLSearchParams({ key: http.gameKey, module });
  const session = await connect(`https://${new URL(http.url).hostname}:${info.port}/api/webtransport?${query}`, info, http.timeoutMs);
  const stream = await session.createBidirectionalStream();

  return new ModuleTransport(session, stream.writable.getWriter(), stream.readable, http.timeoutMs);
}
