import type { Auth } from "./auth.js";
import { AnsekaiError } from "./errors.js";
import { browserModes, locate, moveHome, type HttpOptions } from "./http.js";
import { fileError, type Connection, type FileHead, type FileReply, type Protocol, type Transport } from "./transport.js";
import { openModules, webTransportAvailable } from "./webtransport.js";
import { moveFile } from "./websocket.js";

export type FileAccess = "private" | "players" | "public";

export type StoredFile = {
  id: string; // Stays the same for the whole life of the file, even when its bytes are replaced
  name: string;
  contentType: string;
  size: number;
  etag: string; // SHA-256 of the bytes
  access: FileAccess;
  folder: string; // Like avatars/2026, empty is the root
  ownerId: string | null; // Null for a file of the panel or of a plugin
  createdAt: string;
  updatedAt: string;
};

export type StoredFolder = {
  name: string;
  path: string;
  files: number; // At any depth inside it
  bytes: number;
};

export type FilePage = {
  files: StoredFile[];
  folders: StoredFolder[]; // Right under the folder of the list, only on the first page
  next: string | null; // Pass as after for the next page
};

export type FileBody = Blob | ArrayBuffer | ArrayBufferView | string;

type UploadOptions = { name: string; contentType?: string; access?: FileAccess; folder?: string };
type ReplaceOptions = { name?: string; contentType?: string };
type Transfer = { signal?: AbortSignal }; // Bytes take as long as they take, only a signal stops them

// Every call takes the connection that the module wants, the bytes too: a WebSocket of their own or a stream of WebTransport, HTTP otherwise
export class Storage {
  private readonly http: HttpOptions;
  private readonly auth: Auth;
  private readonly connection: Connection;
  private files: Promise<Transport> | null = null;
  private noWebTransport = false; // The network let no QUIC through, files take the WebSocket from then on

  constructor(http: HttpOptions, auth: Auth, connection: Connection) {
    this.http = http;
    this.auth = auth;
    this.connection = connection;
  }

  // Save bytes as a new file of the signed in player, keep the id of the answer to reach it again
  upload(body: FileBody, options: UploadOptions & Transfer): Promise<StoredFile> {
    const query = new URLSearchParams({ name: options.name });

    if (options.access) {
      query.set("access", options.access);
    }

    if (options.folder) {
      query.set("folder", options.folder);
    }

    return this.send(query, body, options.contentType, options.signal, { name: options.name, access: options.access, folder: options.folder });
  }

  // Put new bytes under the same id, links and saved ids keep working
  replace(id: string, body: FileBody, options: ReplaceOptions & Transfer = {}): Promise<StoredFile> {
    const query = new URLSearchParams({ id, name: options.name ?? "" });

    return this.send(query, body, options.contentType, options.signal, { id, name: options.name ?? "" });
  }

  // Read the bytes of a file, range reads a part of it
  async download(id: string, options: Transfer & { range?: { offset: number; length: number } } = {}): Promise<Uint8Array> {
    const reply = await this.overRoad({ method: "download", key: this.http.gameKey, token: (await this.auth.token()) ?? undefined, id, ...(options.range ?? {}) }, null, options.signal);

    if (reply) {
      return reply.bytes;
    }

    const headers = await this.headers();

    if (options.range) {
      headers.Range = `bytes=${options.range.offset}-${options.range.offset + options.range.length - 1}`;
    }

    const response = await this.fetch(`/api/storage/file?${new URLSearchParams({ id })}`, { method: "GET", headers, signal: options.signal ?? null });

    return new Uint8Array(await response.arrayBuffer());
  }

  // Read a file as text
  async text(id: string, options: Transfer = {}): Promise<string> {
    return new TextDecoder().decode(await this.download(id, options));
  }

  // Read what is known about a file, null means that it isn't there or this player can't see it
  async info(id: string): Promise<StoredFile | null> {
    try {
      return ((await this.auth.call("storage.info", { id }, false)) as { file: StoredFile }).file;
    } catch (error) {
      if (error instanceof AnsekaiError && error.code === "file_not_found") {
        return null;
      }

      throw error;
    }
  }

  // Read the files of the signed in player from the newest, folder opens one folder ("" is the root) and without it every folder counts
  list(options: { folder?: string; playerId?: string; after?: string; limit?: number } = {}): Promise<FilePage> {
    return this.auth.call("storage.list", options) as Promise<FilePage>;
  }

  // Rename a file, change who reads it or move it to another folder
  async update(id: string, changes: { name?: string; access?: FileAccess; folder?: string }): Promise<StoredFile> {
    return ((await this.auth.call("storage.update", { id, ...changes })) as { file: StoredFile }).file;
  }

  // Move a file to another folder, its id stays
  move(id: string, folder: string): Promise<StoredFile> {
    return this.update(id, { folder });
  }

  // Delete a file, its id never comes back
  async delete(id: string): Promise<void> {
    await this.auth.call("storage.delete", { id });
  }

  // Get a link that works without a key until it expires, for img tags, audio and other players
  async url(id: string, options: { expiresIn?: number } = {}): Promise<string> {
    const answer = (await this.auth.call("storage.url", { id, ...options }, false)) as { url: string };

    return `${this.http.url}${answer.url}`;
  }

  // Get the link of a public file, it never expires
  publicUrl(id: string): string {
    return `${this.http.url}/api/storage/file?${new URLSearchParams({ id, key: this.http.gameKey })}`;
  }

  // A file on the road the server named for files, null means that HTTP takes it
  // WebTransport has the WebSocket behind it, a road that breaks gives the file to the next one, an answer of the server stands
  private async overRoad(head: FileHead, body: Blob | null, signal: AbortSignal | undefined): Promise<FileReply | null> {
    const lane = await this.connection.transportOf("storage");
    const road = this.connection.fileRoadOf("storage") ?? (lane.file ? lane.protocol : "http");
    const tries: (() => Promise<FileReply>)[] = [];

    if (road === "webtransport" && lane.protocol === "webtransport" && lane.file) {
      tries.push(() => lane.file!(head, body, { signal }));
    } else if (road === "webtransport" && webTransportAvailable() && !this.noWebTransport) {
      tries.push(async () => (await this.session()).file!(head, body, { signal }));
    }

    if ((road === "webtransport" || road === "websocket") && "WebSocket" in globalThis) {
      tries.push(() => moveFile(this.http, head, body, { signal }));
    }

    for (const attempt of tries) {
      let reply: FileReply;

      try {
        reply = await attempt();
      } catch (error) {
        if (error instanceof AnsekaiError && (error.code === "aborted" || error.status !== 0)) {
          throw error;
        }

        continue;
      }

      const failed = fileError(reply);

      if (failed) {
        throw failed;
      }

      return reply;
    }

    return null;
  }

  // A session of WebTransport for files alone, when storage is on another connection, one that broke is opened again next time
  private session(): Promise<Transport> {
    this.files ??= openModules(this.http, "storage").then(
      (transport) => {
        transport.listen?.({ push: () => {}, lost: () => (this.files = null) });
        return transport;
      },
      (error: unknown) => {
        this.files = null;
        this.noWebTransport = true;
        throw error;
      },
    );

    return this.files;
  }

  // Close the session of files
  close() {
    void this.files?.then((transport) => transport.close()).catch(() => {});
    this.files = null;
  }

  private async send(query: URLSearchParams, body: FileBody, contentType: string | undefined, signal: AbortSignal | undefined, fields: Record<string, string | undefined>): Promise<StoredFile> {
    const headers = await this.headers();

    headers["Content-Type"] = contentType ?? (typeof body === "string" ? "text/plain; charset=utf-8" : body instanceof Blob && body.type ? body.type : "application/octet-stream");

    const token = await this.auth.token();

    if (!token) {
      throw new AnsekaiError("not_signed_in");
    }

    const blob = body instanceof Blob ? body : new Blob([body as BlobPart]);
    const head: FileHead = { method: "upload", key: this.http.gameKey, token, size: blob.size, contentType: headers["Content-Type"] };

    for (const [name, value] of Object.entries(fields)) {
      if (value !== undefined) {
        (head as Record<string, unknown>)[name] = value;
      }
    }

    const reply = await this.overRoad(head, blob, signal);

    if (reply) {
      return (reply.body as { file: StoredFile }).file;
    }

    const response = await this.fetch(`/api/storage/upload?${query}`, { method: "POST", headers, body: body as BodyInit, signal: signal ?? null });

    return ((await response.json()) as { file: StoredFile }).file;
  }

  private async headers(): Promise<Record<string, string>> {
    const headers: Record<string, string> = { "X-Ansekai-Key": this.http.gameKey };
    const token = await this.auth.token();

    if (token) {
      headers.Authorization = `Bearer ${token}`;
    }

    return headers;
  }

  private async fetch(path: string, init: RequestInit, retried = false): Promise<Response> {
    await locate(this.http);

    let response: Response;

    try {
      response = await this.http.fetch(`${this.http.url}${path}`, init);
    } catch (error) {
      throw new AnsekaiError(error instanceof DOMException && error.name === "AbortError" ? "aborted" : "network_error");
    }

    // The bytes went over HTTP, the answer still says where the module and its files want to be next time
    this.connection.setFileRoad("storage", response.headers.get("X-Ansekai-Files"));

    const protocol = response.headers.get("X-Ansekai-Protocol");

    if (protocol) {
      this.connection.hint("storage", protocol as Protocol, browserModes(response.headers.get("X-Ansekai-Browser")?.split(",")));
    }

    // The game lives on another server, a body that is a stream can't be sent twice so only a download follows it
    if (response.status === 421 && !retried && !(init.body instanceof ReadableStream)) {
      const body = (await response.json().catch(() => null)) as { home?: string } | null;

      if (body?.home) {
        await moveHome(this.http, body.home);

        return this.fetch(path, init, true);
      }
    }

    if (!response.ok) {
      const body = (await response.json().catch(() => null)) as { error?: string; retryAfter?: number } | null;

      throw new AnsekaiError(body?.error ?? "server_error", response.status, body?.retryAfter ?? 0);
    }

    return response;
  }
}
