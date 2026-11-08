import { AnteikuError } from "./errors.js";
import type { Protocol } from "./transport.js";

export type HttpOptions = {
  url: string;
  gameKey: string;
  timeoutMs: number;
  fetch: typeof globalThis.fetch;
};

type RequestOptions = {
  method: "GET" | "POST";
  token?: string | undefined;
  body?: unknown;
};

// Every call to the server goes through here, modules only know paths and bodies
export async function request<Result>(
  options: HttpOptions,
  path: string,
  call: RequestOptions,
  onProtocol?: (protocol: Protocol) => void,
  onLane?: (lane: string) => void,
): Promise<Result> {
  const headers: Record<string, string> = { "X-Anteiku-Key": options.gameKey };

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
    throw new AnteikuError(error instanceof DOMException && error.name === "TimeoutError" ? "timeout" : "network_error");
  }

  const protocol = response.headers.get("X-Anteiku-Protocol");

  if (protocol === "websocket" || protocol === "tcp" || protocol === "udp") {
    onProtocol?.(protocol);
  }

  const lane = response.headers.get("X-Anteiku-Lane");

  if (lane) {
    onLane?.(lane);
  }

  const body = (await response.json().catch(() => null)) as { error?: string; retryAfter?: number } | null;

  if (!response.ok) {
    throw new AnteikuError(body?.error ?? "server_error", response.status, body?.retryAfter ?? 0);
  }

  return body as Result;
}
