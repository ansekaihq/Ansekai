import { Auth } from "./auth.js";
import { Cache } from "./cache.js";
import { Data } from "./data.js";
import { Storage } from "./files.js";
import { AnsekaiError } from "./errors.js";
import { Plugins } from "./plugins.js";
import { Realtime } from "./realtime.js";
import { Rooms } from "./rooms.js";
import { browserStorage, memoryStorage, type SessionStorage } from "./storage.js";
import { Connection, httpTransport, type LiveProtocol, type Protocol } from "./transport.js";
import { locate, type HttpOptions } from "./http.js";
import { openModules, webTransportAvailable } from "./webtransport.js";
import { openSocket } from "./websocket.js";

export type ClientOptions = {
  url: string; // Address of your Ansekai server
  gameKey: string; // From the SDK page of the panel
  storage?: SessionStorage; // localStorage in a browser, memory anywhere else
  timeoutMs?: number;
  fetch?: typeof globalThis.fetch;
};

const defaultTimeoutMs = 10000;

export class Ansekai {
  readonly auth: Auth;
  readonly data: Data;
  readonly realtime: Realtime;
  readonly plugins: Plugins;
  readonly storage: Storage;
  readonly cache: Cache;
  readonly rooms: Rooms;
  private readonly connection: Connection;

  constructor(options: ClientOptions) {
    if (!options.url || !options.gameKey) {
      throw new AnsekaiError("invalid_key");
    }

    const inBrowser = "localStorage" in globalThis;
    const storage = options.storage ?? (inBrowser ? browserStorage() : memoryStorage());
    const url = options.url.replace(/\/+$/, "");
    const http: HttpOptions = {
      url,
      origin: url,
      gameKey: options.gameKey,
      timeoutMs: options.timeoutMs ?? defaultTimeoutMs,
      fetch: options.fetch ?? globalThis.fetch.bind(globalThis),
      storage,
    };

    const inNode = typeof process !== "undefined" && process.versions?.node !== undefined;

    const open = async (protocol: LiveProtocol, module: string) => {
      await locate(http);

      if (protocol === "websocket") {
        return openSocket(http, module);
      }

      // A network that blocks UDP keeps the WebSocket behind it, WebTransport isn't tried again by this client
      if (protocol === "webtransport") {
        try {
          return await openModules(http, module);
        } catch (error) {
          reachable.splice(reachable.indexOf("webtransport"), 1);
          throw error;
        }
      }

      const { openLink } = await import(/* webpackIgnore: true */ /* @vite-ignore */ "./link.js");

      return openLink(http, protocol, module);
    };

    // A browser has no TCP or UDP, it knows what the module wants and stays where it can
    const reachable: LiveProtocol[] = "WebSocket" in globalThis ? ["websocket"] : [];

    if (webTransportAvailable()) {
      reachable.push("webtransport");
    }

    if (inNode) {
      reachable.push("tcp", "udp");
    }

    this.connection = new Connection(httpTransport(http), open, reachable);
    this.auth = new Auth(this.connection, options.gameKey, storage);
    this.data = new Data(this.auth);
    this.realtime = new Realtime(this.connection, this.auth);
    this.plugins = new Plugins(this.auth);
    this.storage = new Storage(http, this.auth, this.connection);
    this.cache = new Cache(this.auth);
    this.rooms = new Rooms(http, this.auth);
  }

  // The connection that the calls of auth use now
  get protocol(): Protocol {
    return this.protocolOf("auth");
  }

  // The connection that auth asked for, a browser can stay behind it
  get preferredProtocol(): Protocol {
    return this.preferredProtocolOf("auth");
  }

  // The same for any module, every module has its own connection
  protocolOf(module: string): Protocol {
    return this.connection.protocolOf(module);
  }

  preferredProtocolOf(module: string): Protocol {
    return this.connection.preferredProtocolOf(module);
  }

  // Close the connections that stay open, Node can then leave
  close() {
    this.realtime.close();
    this.storage.close();
    this.connection.close();
  }
}

export function createClient(options: ClientOptions): Ansekai {
  return new Ansekai(options);
}
