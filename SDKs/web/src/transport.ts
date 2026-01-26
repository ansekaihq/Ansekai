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

type Opener = (protocol: "tcp" | "udp") => Promise<Transport>;

// Calls go through one connection, when the server names another one the next calls move there
export class Connection {
  private active: Transport;
  private readonly http: Transport;
  private readonly open: Opener | null;
  private wanted: Protocol = "http";
  private moving: Promise<void> | null = null;

  // Without an opener the client stays on HTTP, a browser can't open TCP or UDP
  constructor(http: Transport, open: Opener | null) {
    this.http = http;
    this.active = http;
    this.open = open;
  }

  // The connection that calls use now
  get protocol(): Protocol {
    return this.active.protocol;
  }

  // The connection that the module asked for
  get preferredProtocol(): Protocol {
    return this.wanted;
  }

  async send(call: Call): Promise<unknown> {
    await this.moving;

    const answer = await this.active.send(call);

    this.follow(answer.protocol ?? this.active.protocol);

    return answer.body;
  }

  // A failed move changes nothing, the current connection keeps working
  private follow(protocol: Protocol) {
    this.wanted = protocol;

    if (protocol === this.active.protocol || this.moving) {
      return;
    }

    if (protocol === "http") {
      this.replace(this.http);
      return;
    }

    if (!this.open) {
      return;
    }

    this.moving = this.open(protocol)
      .then((transport) => this.replace(transport))
      .catch(() => {})
      .finally(() => {
        this.moving = null;
      });
  }

  private replace(transport: Transport) {
    const old = this.active;

    this.active = transport;

    if (old !== this.http) {
      old.close();
    }
  }

  close() {
    this.replace(this.http);
  }
}
