import { AnsekaiError } from "./errors.js";
import type { SessionStorage } from "./storage.js";
import type { LiveProtocol, Protocol } from "./transport.js";

export type HttpOptions = {
  url: string; // The server of the game, the home that holds it once it is known
  origin: string; // The address the game was given, any server of the network answers where the home is
  gameKey: string;
  timeoutMs: number;
  fetch: typeof globalThis.fetch;
  storage?: SessionStorage | undefined;
  located?: Promise<void> | undefined;
};

const homeKey = (options: HttpOptions) => `ansekai.home.${options.gameKey}`;

// Every game lives on one server for life, the SDK asks once where and remembers it on the device
export function locate(options: HttpOptions): Promise<void> {
  options.located ??= (async () => {
    const remembered = await options.storage?.get(homeKey(options));

    if (remembered) {
      options.url = remembered;
      return;
    }

    try {
      const response = await options.fetch(`${options.origin}/api/network/home`, {
        headers: { "X-Ansekai-Key": options.gameKey },
        signal: AbortSignal.timeout(options.timeoutMs),
      });
      const body = response.ok ? ((await response.json()) as { home?: string }) : null;

      if (body?.home) {
        await moveHome(options, body.home);
      }
    } catch {
      // A server from before networks or one that is down, the calls stay on the address the game was given
    }
  })();

  return options.located;
}

// A server said that the game lives elsewhere
export async function moveHome(options: HttpOptions, home: string): Promise<void> {
  options.url = home.replace(/\/+$/, "");
  await options.storage?.set(homeKey(options), options.url);
}

// A remembered home that doesn't answer may be a stale note, the next call asks again
async function forgetHome(options: HttpOptions): Promise<boolean> {
  if (options.url === options.origin) {
    return false;
  }

  await options.storage?.remove(homeKey(options));
  options.url = options.origin;
  options.located = undefined;
  await locate(options);

  return true;
}

type RequestOptions = {
  method: "GET" | "POST";
  token?: string | undefined;
  body?: unknown;
};

// The browser modes the server named, anything else it may name one day is skipped
export function browserModes(value: unknown): LiveProtocol[] | undefined {
  if (!Array.isArray(value)) {
    return undefined;
  }

  const modes = value.filter((mode): mode is LiveProtocol => mode === "webtransport" || mode === "websocket");

  return modes.length > 0 ? modes : undefined;
}

// Every call to the server goes through here, modules only know paths and bodies
export async function request<Result>(
  options: HttpOptions,
  path: string,
  call: RequestOptions,
  onProtocol?: (protocol: Protocol, browser: LiveProtocol[] | undefined) => void,
  onLane?: (lane: string) => void,
  onFiles?: (road: string) => void,
  retried = false,
): Promise<Result> {
  await locate(options);

  const headers: Record<string, string> = { "X-Ansekai-Key": options.gameKey };

  if (call.body !== undefined) {
    headers["Content-Type"] = "application/json";
  }

  if (call.token) {
    headers.Authorization = `Bearer ${call.token}`;
  }

  let response: Response;

  try {
    response = await options.fetch(`${options.url}${path}`, {
      method: call.method,
      headers,
      body: call.body === undefined ? null : JSON.stringify(call.body),
      signal: AbortSignal.timeout(options.timeoutMs),
    });
  } catch (error) {
    if (!retried && (await forgetHome(options))) {
      return request(options, path, call, onProtocol, onLane, onFiles, true);
    }

    throw new AnsekaiError(error instanceof DOMException && error.name === "TimeoutError" ? "timeout" : "network_error");
  }

  const protocol = response.headers.get("X-Ansekai-Protocol");

  if (protocol === "websocket" || protocol === "webtransport" || protocol === "tcp" || protocol === "udp") {
    onProtocol?.(protocol, browserModes(response.headers.get("X-Ansekai-Browser")?.split(",")));
  }

  const lane = response.headers.get("X-Ansekai-Lane");

  if (lane) {
    onLane?.(lane);
  }

  // A call of storage says where the bytes of its files go
  const files = response.headers.get("X-Ansekai-Files");

  if (files) {
    onFiles?.(files);
  }

  const body = (await response.json().catch(() => null)) as { error?: string; retryAfter?: number; home?: string } | null;

  // The game lives on another server, the call goes there once
  if (response.status === 421 && body?.home && !retried) {
    await moveHome(options, body.home);

    return request(options, path, call, onProtocol, onLane, onFiles, true);
  }

  if (!response.ok) {
    throw new AnsekaiError(body?.error ?? "server_error", response.status, body?.retryAfter ?? 0);
  }

  return body as Result;
}
