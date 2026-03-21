import { AnteikuError } from "./errors.js";
import { request, type HttpOptions } from "./http.js";

export type Protocol = "http" | "tcp" | "udp";

// What a module asks for, every connection carries the same calls
export type Call = {
  method: string; // Like auth.login
  params?: Record<string, unknown>;
  token?: string | undefined;
};

export type Answer = {
  body: unknown;
  protocol?: Protocol; // The connection that the module wants, set when this one is the wrong one
};

export type Transport = {
  readonly protocol: Protocol;
  send(call: Call): Promise<Answer>;
  close(): void;
};

type Route = { path: string; verb: "GET" | "POST" };

const routes: Record<string, Route> = {
  "auth.register": { path: "/api/players/register", verb: "POST" },
  "auth.login": { path: "/api/players/login", verb: "POST" },
  "auth.logout": { path: "/api/players/logout", verb: "POST" },
  "auth.me": { path: "/api/players/me", verb: "GET" },
  "data.get": { path: "/api/data/get", verb: "POST" },
  "data.list": { path: "/api/data/list", verb: "POST" },
  "data.set": { path: "/api/data/set", verb: "POST" },
  "data.delete": { path: "/api/data/delete", verb: "POST" },
  "data.increment": { path: "/api/data/increment", verb: "POST" },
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

      const body = await request<unknown>(
        options,
        route.path,
        { method: route.verb, token: call.token, body: route.verb === "POST" ? (call.params ?? {}) : undefined },
        (value) => {
          protocol = value;
        },
      );

      return protocol ? { body, protocol } : { body };
    },
  };
}

type Opener = (protocol: "tcp" | "udp", module: string) => Promise<Transport>;

type Lane = {
  active: Transport;
  wanted: Protocol;
  moving: Promise<void> | null;
};

// Every module has its own road, when the server names another one the next calls of that module move there
export class Connection {
  private readonly http: Transport;
  private readonly open: Opener | null;
  private readonly lanes = new Map<string, Lane>();

  // Without an opener the client stays on HTTP, a browser can't open TCP or UDP
  constructor(http: Transport, open: Opener | null) {
    this.http = http;
    this.open = open;
  }

  // The connection that the calls of a module use now
  protocolOf(module: string): Protocol {
    return this.lane(module).active.protocol;
  }

  // The connection that a module asked for
  preferredProtocolOf(module: string): Protocol {
    return this.lane(module).wanted;
  }

  async send(call: Call): Promise<unknown> {
    const module = call.method.split(".")[0] ?? "";
    const lane = this.lane(module);

    await lane.moving;

    const answer = await lane.active.send(call);

    this.follow(lane, module, answer.protocol ?? lane.active.protocol);

    return answer.body;
  }

  private lane(module: string): Lane {
    let lane = this.lanes.get(module);

    if (!lane) {
      lane = { active: this.http, wanted: "http", moving: null };
      this.lanes.set(module, lane);
    }

    return lane;
  }

  // A failed move changes nothing, the current connection keeps working
  private follow(lane: Lane, module: string, protocol: Protocol) {
    lane.wanted = protocol;

    if (protocol === lane.active.protocol || lane.moving) {
      return;
    }

    if (protocol === "http") {
      this.replace(lane, this.http);
      return;
    }

    if (!this.open) {
      return;
    }

    lane.moving = this.open(protocol, module)
      .then((transport) => this.replace(lane, transport))
      .catch(() => {})
      .finally(() => {
        lane.moving = null;
      });
  }

  private replace(lane: Lane, transport: Transport) {
    const old = lane.active;

    lane.active = transport;

    if (old !== this.http) {
      old.close();
    }
  }

  close() {
    for (const lane of this.lanes.values()) {
      this.replace(lane, this.http);
    }
  }
}
