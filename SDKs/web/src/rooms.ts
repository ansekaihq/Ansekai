import type { Auth } from "./auth.js";
import { AnteikuError } from "./errors.js";
import { locate, request, type HttpOptions } from "./http.js";
import type { Transport } from "./transport.js";
import { openWebTransport, webTransportAvailable, type WebTransportInfo } from "./webtransport.js";
import { packets, WireReader, WireWriter } from "./wire.js";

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

// What changed in the state of the room, a full change replaces everything that was there
export type StateChange = { set: Record<string, unknown>; removed: string[]; full: boolean; time: number };

// Binary is smaller and carries Vector3, JSON is easier to read in the tools of a browser
export type RoomFormat = "binary" | "json";

type Events<Message> = {
  message: (message: Message) => void; // What the code of the room sent with send or broadcast
  state: (change: StateChange) => void; // The code wrote anteiku.room.state, room.state has it already
  closed: (closed: RoomClosed) => void; // The room ended, the socket is closed
  kicked: () => void; // The code sent this player out, it can join again
  lost: () => void; // The connection dropped without the room ending
};

// How a room is reached, the template picks it and a browser always takes the WebSocket
export type RoomConnection = {
  mode: "websocket" | "webtransport" | "tcp" | "udp";
  delivery: string;
  encryption: string;
  keyExchange: string;
};

// The line between a player and its room, a WebSocket or a link of TCP or UDP
type Pipe = {
  readonly protocol: "websocket" | "webtransport" | "tcp" | "udp";
  readonly format: RoomFormat;
  ack?(seq: number): void; // Only where the state may get lost, the room resends it until this comes
  say(type: string, data?: unknown): Promise<unknown>;
  input(data: unknown): void; // No reply, the room hears it as a message
  pong(time: number): void;
  close(): void;
};

const assignedPollMs = 2000;
const matchPollMs = 1000;
const pingRounds = 3;
const webTransportTimeoutMs = 4000; // A network that blocks UDP takes the WebSocket after this
const clockSmoothing = 0.2; // How much one ping of the room moves the clock
const defaultDelay = 0.1; // Seconds behind the server that other players are drawn, the server allows a shot this far back
const inNode = typeof process !== "undefined" && process.versions?.node !== undefined;

type PipeEvents = { push(text: string): void; packet(bytes: Uint8Array): void; lost(): void };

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

  const pipe: Pipe = {
    protocol: "websocket",
    format: "json",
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
    input: (data) => void pipe.say("message", data).catch(() => {}),
    pong: (time) => void pipe.say("pong", { time }).catch(() => {}),
    close: () => socket.close(),
  };

  return pipe;
}

// A reply of the binary format: the id it answers, its status and its body
function readReply(bytes: Uint8Array): { id: number; status: number; body: { error?: string } } {
  const reader = new WireReader(bytes);

  reader.byte();

  return { id: reader.varint(), status: reader.varint(), body: (reader.value() ?? {}) as { error?: string } };
}

function settle(entry: Waiting | undefined, reply: { status: number; body: { error?: string } }) {
  if (reply.status >= 400) {
    entry?.reject(new AnteikuError(reply.body.error ?? "room_error", reply.status));
  } else {
    entry?.resolve(reply.body);
  }
}

// The same WebSocket in binary frames, a call has an id and the reply names it
function binarySocketPipe(socket: WebSocket, events: PipeEvents): Pipe {
  const waiting = new Map<number, Waiting>();
  let nextId = 0;

  socket.binaryType = "arraybuffer";
  socket.addEventListener("message", (event) => {
    if (typeof event.data === "string") {
      events.push(event.data);
      return;
    }

    const bytes = new Uint8Array(event.data as ArrayBuffer);

    if (bytes[0] !== packets.reply) {
      events.packet(bytes);
      return;
    }

    const reply = readReply(bytes);
    const entry = waiting.get(reply.id);

    waiting.delete(reply.id);
    settle(entry, reply);
  });

  socket.addEventListener("close", () => {
    for (const entry of waiting.values()) {
      entry.reject(new AnteikuError("network_error"));
    }

    waiting.clear();
    events.lost();
  });

  const send = (bytes: Uint8Array<ArrayBuffer>) => {
    if (socket.readyState === WebSocket.OPEN) {
      socket.send(bytes);
    }
  };

  return {
    protocol: "websocket",
    format: "binary",
    say(type, data) {
      if (socket.readyState !== WebSocket.OPEN) {
        return Promise.reject(new AnteikuError("room_not_found"));
      }

      const id = ++nextId;

      return new Promise((resolve, reject) => {
        waiting.set(id, { resolve, reject });
        send(new WireWriter().byte(packets.call).varint(id).text(type).value(data).bytes());
      });
    },
    input: (data) => send(new WireWriter().byte(packets.input).value(data).bytes()),
    pong: (time) => send(new WireWriter().byte(packets.pong).f64(time).bytes()),
    close: () => socket.close(),
  };
}

// A link calls like the modules do, the type goes as the method, in the binary format the packet goes as it is
function linkPipe(link: Transport, events: PipeEvents, format: RoomFormat): Pipe {
  link.listen?.({ push: (text) => events.push(text), pushBytes: (bytes) => events.packet(bytes), lost: () => events.lost() });

  const send = (bytes: Uint8Array) => void link.sendBytes?.(bytes).catch(() => {});
  let nextId = 0;

  if (format === "binary" && link.sendBytes) {
    return {
      protocol: link.protocol as "tcp" | "udp",
      format: "binary",
      async say(type, data) {
        const id = ++nextId;
        const reply = readReply(await link.sendBytes!(new WireWriter().byte(packets.call).varint(id).text(type).value(data).bytes()));

        return new Promise((resolve, reject) => settle({ resolve, reject }, reply));
      },
      input: (data) => send(new WireWriter().byte(packets.input).value(data).bytes()),
      pong: (time) => send(new WireWriter().byte(packets.pong).f64(time).bytes()),
      close: () => link.close(),
    };
  }

  const pipe: Pipe = {
    protocol: link.protocol as "tcp" | "udp",
    format: "json",
    async say(type, data) {
      return (await link.send({ method: type, params: data === undefined ? {} : { data } })).body;
    },
    input: (data) => void pipe.say("message", data).catch(() => {}),
    pong: (time) => void pipe.say("pong", { time }).catch(() => {}),
    close: () => link.close(),
  };

  return pipe;
}

// One room that this player is in, its connection stays open until the room or the player leaves
export class Room<Message = unknown> {
  readonly info: RoomInfo;
  players: string[] = [];
  private pipe: Pipe | null = null;
  private readonly listeners: { [Name in keyof Events<Message>]: Set<Events<Message>[Name]> } = {
    message: new Set(),
    state: new Set(),
    closed: new Set(),
    kicked: new Set(),
    lost: new Set(),
  };
  private ended = false;
  private offset: number | null = null; // The clock of the room minus the one here, in seconds
  private rtt: number | null = null;
  private readonly names = new Map<number, string>(); // Keys of the state by their number, the binary format sends a key once
  private stateSeq = 0; // The newest change of the state here, a datagram that comes late is older
  // What the code wrote with anteiku.room.state, changes come by themselves
  readonly state = new Map<string, unknown>();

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

  get format(): RoomFormat {
    return this.pipe?.format ?? "json";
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
  // In the binary format a Vector3 goes too, the code gets it as a table with x, y and z
  async send(message: unknown): Promise<void> {
    await this.say("message", message);
  }

  // The same without waiting for the room to take it, for inputs of every frame
  input(message: unknown): void {
    if (!this.ended) {
      this.pipe?.input(message);
    }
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
      packet: (bytes) => this.receivePacket(bytes),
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
    this.pipe?.pong(time);
  }

  private changeState(change: StateChange) {
    if (change.full) {
      this.state.clear();
    }

    for (const key of change.removed) {
      this.state.delete(key);
    }

    for (const [key, value] of Object.entries(change.set)) {
      this.state.set(key, value);
    }

    this.listeners.state.forEach((listener) => listener(change));
  }

  private event(name: string, data: unknown, reason?: string, result?: unknown) {
    if (name === "room.message") {
      this.listeners.message.forEach((listener) => listener(data as Message));
    } else if (name === "room.kicked") {
      this.end();
      this.listeners.kicked.forEach((listener) => listener());
    } else if (name === "room.closed") {
      this.end();
      this.listeners.closed.forEach((listener) => listener({ reason: reason ?? "", result: result ?? null }));
    }
  }

  private receivePacket(bytes: Uint8Array) {
    const reader = new WireReader(bytes);
    const kind = reader.byte();

    if (kind === packets.event) {
      const name = reader.text();
      const data = reader.value() as { reason?: string; result?: unknown } | null;

      this.event(name, data, data?.reason, data?.result);
    } else if (kind === packets.ping) {
      const time = reader.f64();
      const rtt = reader.f64();

      this.clock(time, Number.isNaN(rtt) ? null : rtt);
    } else if (kind === packets.state) {
      const seq = reader.varint();

      if (seq <= this.stateSeq) {
        return;
      }

      this.stateSeq = seq;

      const full = reader.byte() === 1;
      const time = reader.f64();

      if (full) {
        this.names.clear();
      }

      for (let count = reader.varint(); count > 0; count--) {
        const id = reader.varint();

        this.names.set(id, reader.text());
      }

      const set: Record<string, unknown> = {};
      const removed: string[] = [];

      for (let count = reader.varint(); count > 0; count--) {
        const key = this.names.get(reader.varint());
        const value = reader.value();

        if (key !== undefined) {
          set[key] = value;
        }
      }

      for (let count = reader.varint(); count > 0; count--) {
        const id = reader.varint();
        const key = this.names.get(id);

        this.names.delete(id);

        if (key !== undefined) {
          removed.push(key);
        }
      }

      this.changeState({ set, removed, full, time });
      this.pipe?.ack?.(seq);
    }
  }

  private end() {
    this.ended = true;
    this.pipe?.close();
  }

  private receive(text: string) {
    const message = JSON.parse(text) as {
      event?: string;
      data?: Message;
      reason?: string;
      result?: unknown;
      time?: number;
      rtt?: number | null;
      set?: Record<string, unknown>;
      removed?: string[];
      full?: boolean;
    };

    if (message.event === "room.ping" && typeof message.time === "number") {
      this.clock(message.time, message.rtt ?? null);
    } else if (message.event === "room.state") {
      this.changeState({ set: message.set ?? {}, removed: message.removed ?? [], full: message.full ?? false, time: message.time ?? 0 });
    } else if (message.event) {
      this.event(message.event, message.data, message.reason, message.result);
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
  // Binary is the format unless JSON is asked for
  async join<Message = unknown>(roomId: string, options: { format?: RoomFormat } = {}): Promise<Room<Message>> {
    const format = options.format ?? "binary";
    const answer = (await this.call("/api/rooms/join", { room: roomId })) as { ticket: string; url: string; room: RoomInfo; webtransport: WebTransportInfo | null };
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
          return linkPipe(await openSession(target, mode, "/api/rooms/link", { ticket: answer.ticket }), events, format);
        }
      }

      let ticket = answer.ticket;

      // A browser takes WebTransport when the template asks for it, a network that blocks UDP falls back to the WebSocket with a new ticket
      if (mode === "webtransport" && format === "binary" && answer.webtransport && webTransportAvailable()) {
        const address = `https://${new URL(target.url).hostname}:${answer.webtransport.port}/api/rooms/webtransport?ticket=${encodeURIComponent(ticket)}`;

        try {
          const pipe = await openWebTransport(address, answer.webtransport, events, webTransportTimeoutMs);

          return { protocol: "webtransport", format: "binary", ...pipe };
        } catch {
          ticket = ((await this.call("/api/rooms/join", { room: roomId })) as { ticket: string }).ticket;
        }
      }

      const socket = new WebSocket(`${target.url.replace(/^http/, "ws")}/api/socket?ticket=${encodeURIComponent(ticket)}`);

      await new Promise<void>((resolve, reject) => {
        socket.addEventListener("open", () => resolve(), { once: true });
        socket.addEventListener("error", () => reject(new AnteikuError("network_error")), { once: true });
      });

      return format === "binary" ? binarySocketPipe(socket, events) : socketPipe(socket, events);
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
