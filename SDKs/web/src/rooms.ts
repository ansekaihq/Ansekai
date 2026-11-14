import type { Auth } from "./auth.js";
import { AnteikuError } from "./errors.js";
import { locate, request, type HttpOptions } from "./http.js";
import type { Transport } from "./transport.js";

export type RoomInfo = {
  id: string;
  template: string;
  region: string;
  tickRate: number;
  players: number;
  maxPlayers: number;
  closesIn: number; // Seconds until its lifetime is up
  connection: RoomConnection;
};

export type RoomClosed = { reason: string; result: unknown };

type Events<Message> = {
  message: (message: Message) => void; // What the code of the room sent with send or broadcast
  closed: (closed: RoomClosed) => void; // The room ended, the socket is closed
  kicked: () => void; // The code sent this player out, it can join again
  lost: () => void; // The connection dropped without the room ending
};

// How a room is reached, the template picks it and a browser always takes the WebSocket
export type RoomConnection = {
  mode: "websocket" | "tcp" | "udp";
  delivery: string;
  encryption: string;
  keyExchange: string;
};

// The line between a player and its room, a WebSocket or a link of TCP or UDP
type Pipe = {
  readonly protocol: "websocket" | "tcp" | "udp";
  say(type: string, data?: unknown): Promise<unknown>;
  close(): void;
};

const assignedPollMs = 2000;
const inNode = typeof process !== "undefined" && process.versions?.node !== undefined;

type PipeEvents = { push(text: string): void; lost(): void };

type Waiting = { resolve: (body: unknown) => void; reject: (error: AnteikuError) => void };

function socketPipe(socket: WebSocket, events: PipeEvents): Pipe {
  const waiting = new Map<number, Waiting>();
  let nextId = 0;

  socket.addEventListener("message", (event) => {
    const message = JSON.parse(String(event.data)) as { id?: number; reply?: { status: number; body: { error?: string } } };

    if (!message.reply || message.id === undefined) {
      events.push(String(event.data));
      return;
    }

    const entry = waiting.get(message.id);

    waiting.delete(message.id);

    if (message.reply.status >= 400) {
      entry?.reject(new AnteikuError(message.reply.body.error ?? "room_error", message.reply.status));
    } else {
      entry?.resolve(message.reply.body);
    }
  });

  socket.addEventListener("close", () => {
    for (const entry of waiting.values()) {
      entry.reject(new AnteikuError("network_error"));
    }

    waiting.clear();
    events.lost();
  });

  return {
    protocol: "websocket",
    say(type, data) {
      if (socket.readyState !== WebSocket.OPEN) {
        return Promise.reject(new AnteikuError("room_not_found"));
      }

      const id = ++nextId;

      return new Promise((resolve, reject) => {
        waiting.set(id, { resolve, reject });
        socket.send(JSON.stringify({ id, type, ...(data === undefined ? {} : { data }) }));
      });
    },
    close: () => socket.close(),
  };
}

// A link calls like the modules do, the type goes as the method
function linkPipe(link: Transport, events: PipeEvents): Pipe {
  link.listen?.({ push: (text) => events.push(text), lost: () => events.lost() });

  return {
    protocol: link.protocol as "tcp" | "udp",
    async say(type, data) {
      return (await link.send({ method: type, params: data === undefined ? {} : { data } })).body;
    },
    close: () => link.close(),
  };
}

// One room that this player is in, its connection stays open until the room or the player leaves
export class Room<Message = unknown> {
  readonly info: RoomInfo;
  players: string[] = [];
  private pipe: Pipe | null = null;
  private readonly listeners: { [Name in keyof Events<Message>]: Set<Events<Message>[Name]> } = {
    message: new Set(),
    closed: new Set(),
    kicked: new Set(),
    lost: new Set(),
  };
  private ended = false;

  constructor(info: RoomInfo) {
    this.info = info;
  }

  get id() {
    return this.info.id;
  }

  // The connection that this room really uses, a browser stays on the WebSocket
  get protocol() {
    return this.pipe?.protocol ?? "websocket";
  }

  // Listen to the room, the result stops listening
  on<Name extends keyof Events<Message>>(name: Name, listener: Events<Message>[Name]): () => void {
    this.listeners[name].add(listener);

    return () => this.listeners[name].delete(listener);
  }

  // Send anything JSON can hold to the code of the room, it hears it in anteiku.on("message")
  async send(message: unknown): Promise<void> {
    await this.say("message", message);
  }

  // Leave the room, its code hears leave
  async leave(): Promise<void> {
    if (this.ended) {
      return;
    }

    await this.say("leave").catch(() => {});
    this.end();
  }

  // The rooms module gives the connection, the first message lets the room reach this player
  async attach(open: (events: PipeEvents) => Promise<Pipe>): Promise<void> {
    this.pipe = await open({
      push: (text) => this.receive(text),
      lost: () => {
        if (!this.ended) {
          this.ended = true;
          this.listeners.lost.forEach((listener) => listener());
        }
      },
    });

    const body = (await this.say("hello")) as { players: string[] };

    this.players = body.players;
  }

  private say(type: string, data?: unknown): Promise<unknown> {
    if (this.ended || !this.pipe) {
      return Promise.reject(new AnteikuError("room_not_found"));
    }

    return this.pipe.say(type, data);
  }

  private end() {
    this.ended = true;
    this.pipe?.close();
  }

  private receive(text: string) {
    const message = JSON.parse(text) as { event?: string; data?: Message; reason?: string; result?: unknown };

    if (message.event === "room.message") {
      this.listeners.message.forEach((listener) => listener(message.data as Message));
    } else if (message.event === "room.kicked") {
      this.end();
      this.listeners.kicked.forEach((listener) => listener());
    } else if (message.event === "room.closed") {
      this.end();
      this.listeners.closed.forEach((listener) => listener({ reason: message.reason ?? "", result: message.result ?? null }));
    }
  }
}

// The Rooms module, rooms run Luau on the server for a match, a lobby or a world
export class Rooms {
  private readonly http: HttpOptions;
  private readonly auth: Auth;

  constructor(http: HttpOptions, auth: Auth) {
    this.http = http;
    this.auth = auth;
  }

  // The newest open room that code sent this player to, null when there is none
  async current(): Promise<RoomInfo | null> {
    const answer = await request<{ room: RoomInfo | null }>(this.http, "/api/rooms/current", { method: "POST", token: await this.playerToken(), body: {} });

    return answer.room;
  }

  // Join an open room, the connection opens and the room hears join
  async join<Message = unknown>(roomId: string): Promise<Room<Message>> {
    const answer = await request<{ ticket: string; room: RoomInfo }>(this.http, "/api/rooms/join", { method: "POST", token: await this.playerToken(), body: { room: roomId } });
    const room = new Room<Message>(answer.room);

    await locate(this.http);
    await room.attach(async (events) => {
      const { mode, keyExchange, encryption } = answer.room.connection;

      // Node speaks TCP and UDP with the keys of TLS, anything else takes the WebSocket that every room has
      if ((mode === "tcp" || mode === "udp") && inNode && keyExchange === "tls") {
        const { openSession, linkCipher } = await import(/* webpackIgnore: true */ /* @vite-ignore */ "./link.js");

        if (linkCipher(encryption)) {
          return linkPipe(await openSession(this.http, mode, "/api/rooms/link", { ticket: answer.ticket }), events);
        }
      }

      const socket = new WebSocket(`${this.http.url.replace(/^http/, "ws")}/api/socket?ticket=${encodeURIComponent(answer.ticket)}`);

      await new Promise<void>((resolve, reject) => {
        socket.addEventListener("open", () => resolve(), { once: true });
        socket.addEventListener("error", () => reject(new AnteikuError("network_error")), { once: true });
      });

      return socketPipe(socket, events);
    });

    return room;
  }

  // Wait until code sends this player to a room, the result stops waiting
  onAssigned(listener: (room: RoomInfo) => void): () => void {
    let last: string | null = null;
    let stopped = false;

    const look = async () => {
      if (stopped) {
        return;
      }

      try {
        const room = await this.current();

        if (room && room.id !== last && !stopped) {
          last = room.id;
          listener(room);
        }
      } catch {
        // A lost check is tried again with the next one
      }

      if (!stopped) {
        setTimeout(() => void look(), assignedPollMs);
      }
    };

    void look();

    return () => {
      stopped = true;
    };
  }

  private async playerToken(): Promise<string> {
    const token = await this.auth.token();

    if (!token) {
      throw new AnteikuError("not_signed_in");
    }

    return token;
  }
}
