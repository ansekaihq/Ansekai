import { Auth } from "./auth.js";
import { AnteikuError } from "./errors.js";
import { browserStorage, memoryStorage, type SessionStorage } from "./storage.js";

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

  constructor(options: ClientOptions) {
    if (!options.url || !options.gameKey) {
      throw new AnteikuError("invalid_key");
    }

    const inBrowser = "localStorage" in globalThis;

    this.auth = new Auth(
      {
        url: options.url.replace(/\/+$/, ""),
        gameKey: options.gameKey,
        timeoutMs: options.timeoutMs ?? defaultTimeoutMs,
        fetch: options.fetch ?? globalThis.fetch.bind(globalThis),
      },
      options.storage ?? (inBrowser ? browserStorage() : memoryStorage()),
    );
  }
}

export function createClient(options: ClientOptions): Anteiku {
  return new Anteiku(options);
}
