import type { Auth } from "./auth.js";
import { AnsekaiError } from "./errors.js";
import { locate, moveHome, type HttpOptions } from "./http.js";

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

// Bytes only move over HTTP, every other call takes the connection that the module wants
export class Storage {
  private readonly http: HttpOptions;
  private readonly auth: Auth;

  constructor(http: HttpOptions, auth: Auth) {
    this.http = http;
    this.auth = auth;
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

    return this.send(query, body, options.contentType, options.signal);
  }

  // Put new bytes under the same id, links and saved ids keep working
  replace(id: string, body: FileBody, options: ReplaceOptions & Transfer = {}): Promise<StoredFile> {
    const query = new URLSearchParams({ id, name: options.name ?? "" });

    return this.send(query, body, options.contentType, options.signal);
  }

  // Read the bytes of a file, range reads a part of it
  async download(id: string, options: Transfer & { range?: { offset: number; length: number } } = {}): Promise<Uint8Array> {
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

  private async send(query: URLSearchParams, body: FileBody, contentType: string | undefined, signal: AbortSignal | undefined): Promise<StoredFile> {
    const headers = await this.headers();

    headers["Content-Type"] = contentType ?? (typeof body === "string" ? "text/plain; charset=utf-8" : body instanceof Blob && body.type ? body.type : "application/octet-stream");

    if (!(await this.auth.token())) {
      throw new AnsekaiError("not_signed_in");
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
