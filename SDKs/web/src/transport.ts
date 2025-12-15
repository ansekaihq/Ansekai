import { AnteikuError } from "./errors.js";
import { browserModes, request, type HttpOptions } from "./http.js";

export type Protocol = "http" | "websocket" | "webtransport" | "tcp" | "udp";
export type LiveProtocol = Exclude<Protocol, "http">;

// What a module asks for, every connection carries the same calls
export type Call = {
  method: string; // Like auth.login
  params?: Record<string, unknown>;
  token?: string | undefined;
  lane?: string | undefined; // A road of its own, like the one of a plugin with its own settings
  onLane?: (lane: string | null) => void; // Hears which road the server named for this call
};

export type Answer = {
  body: unknown;
  protocol?: Protocol; // The connection that the module wants, set when this one is the wrong one
  browser?: LiveProtocol[]; // What a browser takes when that is TCP or UDP, in the order it tries them
  lane?: string; // The call has a road of its own, set by the server
};


// What a connection that stays open tells its owner
export type LiveEvents = {
  push(text: string): void;
  pushBytes?(bytes: Uint8Array): void; // A packet of the binary format of rooms
  lost(): void;
};

export type Transport = {
  readonly protocol: Protocol;
  send(call: Call): Promise<Answer>;
  close(): void;
  listen?(events: LiveEvents | null): void; // Only a connection that can hear changes has this
  sendBytes?(data: Uint8Array): Promise<Uint8Array>; // Only TCP and UDP, for rooms that talk in the binary format
};

// What the server answers on a connection that stays open
export function toAnswer(text: string): Answer {
  const answer = JSON.parse(text) as { status: number; body: { error?: string; retryAfter?: number }; protocol?: Protocol; browser?: unknown; lane?: string };
  const browser = browserModes(answer.browser);

  if (answer.status >= 400) {
    const error = new AnteikuError(answer.body.error ?? "server_error", answer.status, answer.body.retryAfter ?? 0);

    if (answer.protocol) {
      error.protocol = answer.protocol;
    }

    if (browser) {
      error.browser = browser;
    }

    if (answer.lane) {
      error.lane = answer.lane;
    }

    throw error;
  }

  return { body: answer.body, ...(answer.protocol ? { protocol: answer.protocol } : {}), ...(browser ? { browser } : {}), ...(answer.lane ? { lane: answer.lane } : {}) };
}

type Route = { path: string; verb: "GET" | "POST" };

const routes: Record<string, Route> = {
  "auth.register": { path: "/api/players/register", verb: "POST" },
  "auth.login": { path: "/api/players/login", verb: "POST" },
  "auth.guest": { path: "/api/players/guest", verb: "POST" },
  "auth.upgrade": { path: "/api/players/upgrade", verb: "POST" },
  "auth.logout": { path: "/api/players/logout", verb: "POST" },
  "auth.me": { path: "/api/players/me", verb: "GET" },
  "data.get": { path: "/api/data/get", verb: "POST" },
  "data.list": { path: "/api/data/list", verb: "POST" },
  "data.set": { path: "/api/data/set", verb: "POST" },
  "data.delete": { path: "/api/data/delete", verb: "POST" },
  "data.increment": { path: "/api/data/increment", verb: "POST" },
  "realtime.get": { path: "/api/realtime/get", verb: "POST" },
  "realtime.list": { path: "/api/realtime/list", verb: "POST" },
  "realtime.set": { path: "/api/realtime/set", verb: "POST" },
  "realtime.delete": { path: "/api/realtime/delete", verb: "POST" },
  "realtime.sync": { path: "/api/realtime/sync", verb: "POST" },
  "plugins.call": { path: "/api/plugins/call", verb: "POST" },
  "storage.info": { path: "/api/storage/info", verb: "POST" },
  "storage.list": { path: "/api/storage/list", verb: "POST" },
  "storage.url": { path: "/api/storage/url", verb: "POST" },
  "storage.update": { path: "/api/storage/update", verb: "POST" },
  "storage.delete": { path: "/api/storage/delete", verb: "POST" },
  "cache.get": { path: "/api/cache/get", verb: "POST" },
  "cache.set": { path: "/api/cache/set", verb: "POST" },
  "cache.delete": { path: "/api/cache/delete", verb: "POST" },
  "cache.increment": { path: "/api/cache/increment", verb: "POST" },
};

export function httpTransport(options: HttpOptions): Transport {
  return {
    protocol: "http",
    close: () => {},
    async send(call) {
      const route = routes[call.method];

      if (!route) {
        throw new AnteikuError("unknown_method");
      }

      let protocol: Protocol | undefined;
      let browser: LiveProtocol[] | undefined;
      let lane: string | undefined;

      try {
        const body = await request<unknown>(
          options,
          route.path,
          { method: route.verb, token: call.token, body: route.verb === "POST" ? (call.params ?? {}) : undefined },
          (value, modes) => {
            protocol = value;
            browser = modes;
          },
          (value) => {
            lane = value;
          },
        );

        return { body, ...(protocol ? { protocol } : {}), ...(browser ? { browser } : {}), ...(lane ? { lane } : {}) };
      } catch (error) {
        if (error instanceof AnteikuError && protocol) {
          error.protocol = protocol;
        }

        if (error instanceof AnteikuError && browser) {
          error.browser = browser;
        }

        if (error instanceof AnteikuError && lane) {
          error.lane = lane;
        }

        throw error;
      }
    },
  };
}

type Opener = (protocol: LiveProtocol, module: string) => Promise<Transport>;

// What a module that needs live changes wants to hear
export type LiveListener = {
  push(text: string): void;
  lost(): void; // The connection is gone, the calls are back on HTTP
  moved(): void; // Another connection took over, the server doesn't know the listens on it
};

type Lane = {
  active: Transport;
  wanted: Protocol;
  browser: LiveProtocol[] | undefined; // What the server said a browser takes for its TCP or UDP
  moving: Promise<void> | null;
  listener: LiveListener | null;
};

// Every module has its own road, when the server names another one the next calls of that module move there
export class Connection {
  private readonly http: Transport;
  private readonly open: Opener;
  private readonly reachable: readonly LiveProtocol[];
  private readonly lanes = new Map<string, Lane>();

  // A browser only reaches WebSocket, the other wishes stay wishes
  constructor(http: Transport, open: Opener, reachable: readonly LiveProtocol[]) {
    this.http = http;
    this.open = open;
    this.reachable = reachable;
  }

  // The connection that the calls of a module use now
  protocolOf(module: string): Protocol {
    return this.lane(module).active.protocol;
  }

  // The connection that a module asked for
  preferredProtocolOf(module: string): Protocol {
    return this.lane(module).wanted;
  }

  async send(call: Call, again = false): Promise<unknown> {
    const module = call.method.split(".")[0] ?? "";
    const key = call.lane ?? module;
    const lane = this.lane(key);

    await lane.moving;

    const used = lane.active.protocol;

    try {
      const answer = await lane.active.send(call);

      // The road that the server named is the one whose wish this answer carries
      call.onLane?.(answer.lane ?? null);
      this.follow(this.lane(answer.lane ?? module), answer.lane ?? module, answer.protocol ?? used, answer.browser);

      return answer.body;
    } catch (error) {
      // A wrong password or a missing path still comes from a server that knows the road
      if (error instanceof AnteikuError && error.status !== 0) {
        const target = error.lane ?? module;
        const wanted = error.protocol ?? used;
        const road = this.lane(target);

        call.onLane?.(error.lane ?? null);
        this.follow(road, target, wanted, error.browser);

        // A module that only takes its own connection refused this one, the same call goes once more on the road it moved to
        if (error.code === "wrong_connection" && !again) {
          await road.moving;

          if (road.active.protocol !== used) {
            return this.send({ ...call, lane: error.lane }, true);
          }
        }
      }

      throw error;
    }
  }

  // Put a module on a connection that hears changes, it stays there until release
  async live(module: string, listener: LiveListener): Promise<void> {
    const lane = this.lane(module);

    lane.listener = listener;

    await lane.moving;

    if (lane.active.listen) {
      return;
    }

    const roads = lane.wanted !== "http" ? this.roads(lane.wanted, lane.browser) : [];
    const wanted = roads.length > 0 ? roads : this.reachable.includes("websocket") ? (["websocket"] as LiveProtocol[]) : [];

    if (wanted.length === 0) {
      throw new AnteikuError("live_connection_needed");
    }

    this.replace(lane, await this.openFirst(wanted, module));
  }

  // Leave the connection that hears changes
  release(module: string) {
    const lane = this.lane(module);

    lane.listener = null;
    this.replace(lane, this.http);
  }

  // Give up on a connection that stopped answering
  drop(module: string) {
    const lane = this.lane(module);
    const listener = lane.listener;

    this.replace(lane, this.http);
    listener?.lost();
  }

  private lane(module: string): Lane {
    let lane = this.lanes.get(module);

    if (!lane) {
      lane = { active: this.http, wanted: "http", browser: undefined, moving: null, listener: null };
      this.lanes.set(module, lane);
    }

    return lane;
  }

  // Where this client can go for a wish, in order: WebTransport has the WebSocket behind it, a browser takes what the server named for TCP or UDP
  private roads(protocol: LiveProtocol, browser: LiveProtocol[] | undefined): LiveProtocol[] {
    const roads: LiveProtocol[] = this.reachable.includes(protocol) ? [protocol] : (protocol === "tcp" || protocol === "udp") ? (browser ?? []) : [];

    if (protocol === "webtransport") {
      roads.push("websocket");
    }

    return [...new Set(roads)].filter((road) => this.reachable.includes(road));
  }

  // The first road that opens, one that fails gives its place to the next
  private async openFirst(roads: LiveProtocol[], module: string): Promise<Transport> {
    let failure: unknown = new AnteikuError("network_error");

    for (const road of roads) {
      if (!this.reachable.includes(road)) {
        continue;
      }

      try {
        return await this.open(road, module);
      } catch (error) {
        failure = error;
      }
    }

    throw failure;
  }

  // A failed move changes nothing, the current connection keeps working
  private follow(lane: Lane, module: string, protocol: Protocol, browser?: LiveProtocol[]) {
    lane.wanted = protocol;
    lane.browser = browser ?? lane.browser;

    if (protocol === lane.active.protocol || lane.moving) {
      return;
    }

    if (protocol === "http") {
      // HTTP can't hear changes, a live module stays where it is
      if (!lane.listener) {
        this.replace(lane, this.http);
      }

      return;
    }

    const roads = this.roads(protocol, lane.browser);

    // Already on the best road this client has for the wish, or on none it can reach
    if (roads.length === 0 || roads[0] === lane.active.protocol) {
      return;
    }

    lane.moving = this.openFirst(roads, module)
      .then((transport) => {
        this.replace(lane, transport);
        lane.listener?.moved();
      })
      .catch(() => {})
      .finally(() => {
        lane.moving = null;
      });
  }

  private replace(lane: Lane, transport: Transport) {
    const old = lane.active;

    lane.active = transport;

    if (old === transport) {
      return;
    }

    if (old !== this.http) {
      old.listen?.(null);
      old.close();
    }

    transport.listen?.({
      push: (text) => lane.listener?.push(text),
      lost: () => {
        if (lane.active === transport) {
          lane.active = this.http;
          lane.listener?.lost();
        }
      },
    });
  }

  close() {
    for (const lane of this.lanes.values()) {
      lane.listener = null;
      this.replace(lane, this.http);
    }
  }
}
