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
  url: string; // The server the room runs on, empty when it is the home of the game
  connection: RoomConnection;
};

export type RoomRegion = { name: string; probe: string | null }; // Probe is a server of the region to ping, empty is the home of the game

export type MatchOptions = {
  region?: string; // Without one the player waits in the closest region of the game
  signal?: AbortSignal; // Stops waiting, the player leaves the line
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
const matchPollMs = 1000;
const pingRounds = 3;
const clockSmoothing = 0.2; // How much one ping of the room moves the clock
const defaultDelay = 0.1; // Seconds behind the server that other players are drawn, the server allows a shot this far back
const inNode = typeof process !== "undefined" && process.versions?.node !== undefined;

type PipeEvents = { push(text: string): void; lost(): void };

// A clock here that never jumps back, the clock of the computer can be set while a room runs
function localSeconds(): number {
  return (performance.timeOrigin + performance.now()) / 1000;
}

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
  private offset: number | null = null; // The clock of the room minus the one here, in seconds
  private rtt: number | null = null;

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

  // The clock of the room in seconds since 1970, the same as anteiku.room.time() in its code, learned from its pings
  serverTime(): number {
    return localSeconds() + (this.offset ?? 0);
  }

  // The moment of the room this player sees others at: they are drawn a delay behind, so a shot sends this as its time
  renderTime(delay = defaultDelay): number {
    return this.serverTime() - delay;
  }

  // Seconds a message takes to the room and back, null before the room measured it
  get ping(): number | null {
    return this.rtt;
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

  // A ping carries the clock of the room, it was sent half a ping ago, the answer goes at once so the room measures the next ping
  private clock(time: number, rtt: number | null) {
    const sample = time + (rtt ?? 0) / 2 - localSeconds();

    this.rtt = rtt;
    this.offset = this.offset === null ? sample : this.offset + (sample - this.offset) * clockSmoothing;
    this.say("pong", { time }).catch(() => {});
  }

  private end() {
    this.ended = true;
    this.pipe?.close();
  }

  private receive(text: string) {
    const message = JSON.parse(text) as { event?: string; data?: Message; reason?: string; result?: unknown; time?: number; rtt?: number | null };

    if (message.event === "room.ping" && typeof message.time === "number") {
      this.clock(message.time, message.rtt ?? null);
    } else if (message.event === "room.message") {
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

  // The newest open room that code, matching or the player itself sent this player to, null when there is none
  async current(): Promise<RoomInfo | null> {
    return (await this.state()).room;
  }

  // Wait in line for a room of a template, it comes back when matching opened one, join it then
  async match(template: string, options: MatchOptions = {}): Promise<RoomInfo> {
    const region = options.region ?? (await this.nearestRegion());
    const before = (await this.state()).room?.id ?? null;

    await this.call("/api/rooms/match", { template, ...(region ? { region } : {}) });

    try {
      for (;;) {
        await new Promise<void>((resolve, reject) => {
          const timer = setTimeout(resolve, matchPollMs);

          options.signal?.addEventListener("abort", () => {
            clearTimeout(timer);
            reject(new AnteikuError("aborted"));
          }, { once: true });
        });

        const state = await this.state();

        if (state.room && state.room.id !== before) {
          return state.room;
        }

        // A line that forgot the player, after a restart of the server or a long wait, takes it again
        if (!state.waiting) {
          await this.call("/api/rooms/match", { template, ...(region ? { region } : {}) });
        }
      }
    } catch (error) {
      await this.cancel().catch(() => {});
      throw error;
    }
  }

  // Leave the line, false when the player wasn't waiting
  async cancel(): Promise<boolean> {
    return ((await this.call("/api/rooms/cancel", {})) as { was: boolean }).was;
  }

  // Open a room of a template that lets players do so, in a region of the game, then join it
  async create(template: string, options: { region?: string; data?: unknown } = {}): Promise<RoomInfo> {
    return ((await this.call("/api/rooms/create", { template, ...options })) as { room: RoomInfo }).room;
  }

  // Open rooms this player can join, of a template or a region
  async list(options: { template?: string; region?: string } = {}): Promise<RoomInfo[]> {
    return ((await this.call("/api/rooms/list", options)) as { rooms: RoomInfo[] }).rooms;
  }

  // The regions rooms of the game open in
  async regions(): Promise<{ regions: RoomRegion[]; default: string }> {
    return (await this.call("/api/rooms/regions", {})) as { regions: RoomRegion[]; default: string };
  }

  // The region whose server answers this device the fastest, the default of the game when nothing answers
  async nearestRegion(): Promise<string> {
    const { regions, default: fallback } = await this.regions();

    if (regions.length < 2) {
      return regions[0]?.name ?? fallback;
    }

    const timed = await Promise.all(regions.map(async (region) => ({ name: region.name, ping: region.probe === null ? null : await this.ping(region.probe || this.http.url) })));
    const best = timed.filter((item): item is { name: string; ping: number } => item.ping !== null).sort((first, second) => first.ping - second.ping)[0];

    return best?.name ?? fallback;
  }

  // Join an open room, the connection opens and the room hears join
  async join<Message = unknown>(roomId: string): Promise<Room<Message>> {
    const answer = (await this.call("/api/rooms/join", { room: roomId })) as { ticket: string; url: string; room: RoomInfo };
    const room = new Room<Message>(answer.room);

    await locate(this.http);

    // A room on another server is reached there, the key of the game and the session stay the same
    const target: HttpOptions = answer.url ? { ...this.http, url: answer.url, origin: answer.url, storage: undefined, located: Promise.resolve() } : this.http;

    await room.attach(async (events) => {
      const { mode, keyExchange, encryption } = answer.room.connection;

      // Node speaks TCP and UDP with the keys of TLS, anything else takes the WebSocket that every room has
      if ((mode === "tcp" || mode === "udp") && inNode && keyExchange === "tls") {
        const { openSession, linkCipher } = await import(/* webpackIgnore: true */ /* @vite-ignore */ "./link.js");

        if (linkCipher(encryption)) {
          return linkPipe(await openSession(target, mode, "/api/rooms/link", { ticket: answer.ticket }), events);
        }
      }

      const socket = new WebSocket(`${target.url.replace(/^http/, "ws")}/api/socket?ticket=${encodeURIComponent(answer.ticket)}`);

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

  private async state(): Promise<{ room: RoomInfo | null; waiting: boolean }> {
    return (await this.call("/api/rooms/current", {})) as { room: RoomInfo | null; waiting: boolean };
  }

  private async call(path: string, body: Record<string, unknown>): Promise<unknown> {
    return request<unknown>(this.http, path, { method: "POST", token: await this.playerToken(), body });
  }

  // The best of a few after one that opens the connection
  private async ping(server: string): Promise<number | null> {
    const address = `${server}/api/network/ping`;

    try {
      await this.http.fetch(address, { cache: "no-store" });

      let best = Number.POSITIVE_INFINITY;

      for (let round = 0; round < pingRounds; round++) {
        const start = performance.now();
        const response = await this.http.fetch(address, { cache: "no-store" });

        if (!response.ok) {
          return null;
        }

        best = Math.min(best, performance.now() - start);
      }

      return best;
    } catch {
      return null;
    }
  }

  private async playerToken(): Promise<string> {
    const token = await this.auth.token();

    if (!token) {
      throw new AnteikuError("not_signed_in");
    }

    return token;
  }
}
