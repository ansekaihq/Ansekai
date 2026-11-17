import { AnsekaiError } from "./errors.js";
import type { HttpOptions } from "./http.js";
import { pieces, toAnswer, type Answer, type Call, type FileHead, type FileMove, type FileReply, type LiveEvents, type Transport } from "./transport.js";

const filePiece = 16 * 1024; // The server takes messages up to this size
const fileAhead = 1024 * 1024; // Bytes that wait in the socket before the next piece goes

type Pending = {
  resolve: (answer: Answer) => void;
  reject: (error: Error) => void;
  timer: ReturnType<typeof setTimeout>;
};

type Message = { event?: string; id?: number; reply?: unknown };

// TLS of the server protects this one, every call and change is one JSON text
class SocketTransport implements Transport {
  readonly protocol = "websocket";
  private readonly socket: WebSocket;
  private readonly http: HttpOptions;
  private readonly timeoutMs: number;
  private readonly pending = new Map<number, Pending>();
  private events: LiveEvents | null = null;
  private nextId = 1;

  constructor(socket: WebSocket, http: HttpOptions) {
    this.socket = socket;
    this.http = http;
    this.timeoutMs = http.timeoutMs;

    socket.addEventListener("message", (event) => this.take(String(event.data)));
    socket.addEventListener("close", () => {
      this.failAll();
      this.events?.lost();
    });
  }

  listen(events: LiveEvents | null) {
    this.events = events;
  }

  send(call: Call): Promise<Answer> {
    if (this.socket.readyState !== this.socket.OPEN) {
      return Promise.reject(new AnsekaiError("network_error"));
    }

    const id = this.nextId++;

    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new AnsekaiError("timeout"));
      }, this.timeoutMs);

      this.pending.set(id, { resolve, reject, timer });
      this.socket.send(JSON.stringify({ id, method: call.method, params: call.params ?? {}, token: call.token }));
    });
  }

  // A file takes a WebSocket of its own, so its bytes never wait in front of the calls on this one
  file(head: FileHead, body: Blob | null, move: FileMove): Promise<FileReply> {
    return moveFile(this.http, head, body, move);
  }

  private take(text: string) {
    const message = JSON.parse(text) as Message;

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
    this.failAll();
    this.socket.close();
  }
}

// A browser can't add headers to a WebSocket, so the key goes in the address
export function openSocket(http: HttpOptions, module: string): Promise<Transport> {
  const query = new URLSearchParams({ key: http.gameKey, module });

  return new Promise((resolve, reject) => {
    const socket = new WebSocket(`${http.url.replace(/^http/, "ws")}/api/socket?${query}`);

    const timer = setTimeout(() => {
      socket.close();
      reject(new AnsekaiError("timeout"));
    }, http.timeoutMs);

    const failed = () => {
      clearTimeout(timer);
      reject(new AnsekaiError("network_error"));
    };

    socket.addEventListener("error", failed, { once: true });
    socket.addEventListener(
      "open",
      () => {
        clearTimeout(timer);
        socket.removeEventListener("error", failed);
        resolve(new SocketTransport(socket, http));
      },
      { once: true },
    );
  });
}

// One file on a WebSocket of its own: the head as text, the bytes of an upload in binary messages, then the answer and the bytes of a download
export function moveFile(http: HttpOptions, head: FileHead, body: Blob | null, move: FileMove): Promise<FileReply> {
  return new Promise((resolve, reject) => {
    const socket = new WebSocket(`${http.url.replace(/^http/, "ws")}/api/socket/file`);
    const received: Uint8Array[] = [];
    let reply: Omit<FileReply, "bytes"> | null = null;
    let length = 0;
    let got = 0;
    let done = false;

    socket.binaryType = "arraybuffer";

    const finish = (error: AnsekaiError | null) => {
      if (done) {
        return;
      }

      done = true;
      move.signal?.removeEventListener("abort", aborted);
      socket.close();

      if (error || !reply) {
        reject(error ?? new AnsekaiError("network_error"));
        return;
      }

      const bytes = new Uint8Array(got);
      let at = 0;

      for (const piece of received) {
        bytes.set(piece, at);
        at += piece.length;
      }

      resolve({ ...reply, bytes });
    };

    const aborted = () => finish(new AnsekaiError("aborted"));

    if (move.signal?.aborted) {
      aborted();
      return;
    }

    move.signal?.addEventListener("abort", aborted, { once: true });

    socket.addEventListener("message", (event) => {
      if (typeof event.data === "string") {
        const head = JSON.parse(event.data) as Omit<FileReply, "bytes"> & { length?: number };

        reply = { status: head.status, headers: head.headers ?? {}, body: head.body };
        length = head.length ?? 0;

        if (got >= length) {
          finish(null);
        }

        return;
      }

      const piece = new Uint8Array(event.data as ArrayBuffer);

      received.push(piece);
      got += piece.length;
      move.onProgress?.(got, length);

      if (reply && got >= length) {
        finish(null);
      }
    });

    socket.addEventListener("close", () => finish(reply && got >= length ? null : new AnsekaiError("network_error")));
    socket.addEventListener("error", () => finish(new AnsekaiError("network_error")));
    socket.addEventListener(
      "open",
      () => {
        socket.send(JSON.stringify(head));

        if (!body) {
          return;
        }

        void (async () => {
          let sent = 0;

          for await (const piece of pieces(body, filePiece)) {
            // A slow network fills the socket, the next piece waits for room
            while (socket.bufferedAmount > fileAhead && !done) {
              await new Promise((wait) => setTimeout(wait, 10));
            }

            if (done) {
              return;
            }

            socket.send(piece);
            sent += piece.length;
            move.onProgress?.(sent, body.size);
          }
        })().catch(() => finish(new AnsekaiError("read_failed")));
      },
      { once: true },
    );
  });
}
