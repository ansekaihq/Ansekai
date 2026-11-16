import { AnsekaiError } from "./errors.js";
import type { HttpOptions } from "./http.js";
import { toAnswer, type Answer, type Call, type LiveEvents, type Transport } from "./transport.js";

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
  private readonly timeoutMs: number;
  private readonly pending = new Map<number, Pending>();
  private events: LiveEvents | null = null;
  private nextId = 1;

  constructor(socket: WebSocket, timeoutMs: number) {
    this.socket = socket;
    this.timeoutMs = timeoutMs;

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
        resolve(new SocketTransport(socket, http.timeoutMs));
      },
      { once: true },
    );
  });
}
