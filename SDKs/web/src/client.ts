import { Auth } from "./auth.js";
import { AnteikuError } from "./errors.js";
import { browserStorage, memoryStorage, type SessionStorage } from "./storage.js";
import { Connection, httpTransport, type Protocol } from "./transport.js";

export type ClientOptions = {
  url: string; // Address of your Anteiku server
  gameKey: string; // From the SDK page of the panel
  storage?: SessionStorage; // localStorage in a browser, memory anywhere else
  timeoutMs?: number;
  fetch?: typeof globalThis.fetch;
};

const defaultTimeoutMs = 10000;

export class Anteiku {
  readonly auth: Auth;
  private readonly connection: Connection;

  constructor(options: ClientOptions) {
    if (!options.url || !options.gameKey) {
      throw new AnteikuError("invalid_key");
    }

    const http = {
      url: options.url.replace(/\/+$/, ""),
      gameKey: options.gameKey,
      timeoutMs: options.timeoutMs ?? defaultTimeoutMs,
      fetch: options.fetch ?? globalThis.fetch.bind(globalThis),
    };

    const inBrowser = "localStorage" in globalThis;
    const inNode = typeof process !== "undefined" && process.versions?.node !== undefined;

    // A browser has no TCP or UDP, it knows what the module wants and stays on HTTP
    const open = inNode
      ? async (protocol: "tcp" | "udp") => {
          const { openLink } = await import(/* webpackIgnore: true */ /* @vite-ignore */ "./link.js");

          return openLink(http, protocol);
        }
      : null;

    this.connection = new Connection(httpTransport(http), open);
    this.auth = new Auth(this.connection, options.gameKey, options.storage ?? (inBrowser ? browserStorage() : memoryStorage()));
  }

  // The connection that calls use now
  get protocol(): Protocol {
    return this.connection.protocol;
  }

  // The connection that the modules asked for, a browser can stay behind it
  get preferredProtocol(): Protocol {
    return this.connection.preferredProtocol;
  }

  // Close the TCP or UDP connection, Node can then leave
  close() {
    this.connection.close();
  }
}

export function createClient(options: ClientOptions): Anteiku {
  return new Anteiku(options);
}
