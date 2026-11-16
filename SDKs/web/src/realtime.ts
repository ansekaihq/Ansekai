import type { Auth } from "./auth.js";
import { AnsekaiError } from "./errors.js";
import type { Connection, LiveListener } from "./transport.js";

export type RealtimeAccess = "public" | "players" | "shared" | "server";

export type RealtimeNode<Value = unknown> = {
  path: string;
  value: Value;
  version: number; // Goes up with every write
  updatedAt: string;
  access: RealtimeAccess;
};

export type RealtimeChange<Value = unknown> = {
  path: string;
  value: Value | null; // Null when the path was deleted
  deleted: boolean;
  revision: number;
};

type Listener = (change: RealtimeChange) => void;
type Check = { version?: number }; // Refuses the write if the path changed, zero means that it must not exist
type Page = { entries: RealtimeNode[]; next: string | null };
type Snapshot = Page & { revision: number };
type Missed = { revision: number; reset: boolean; changes: RealtimeChange[] };

const module = "realtime";
const pingMs = 20000;
const udpPingMs = 5000; // A lost change has no other way to show up, and a router forgets a quiet road
const firstRetryMs = 1000;
const lastRetryMs = 30000;

// Is the path the same as the watched one or under it, the empty path watches everything
function covers(watched: string, path: string) {
  return watched === "" || path === watched || path.startsWith(`${watched}/`);
}

// The Realtime Database module, values that a whole game shares
export class Realtime {
  private readonly connection: Connection;
  private readonly auth: Auth;
  private readonly watches = new Map<string, Set<Listener>>();
  private readonly seen = new Map<string, number>(); // Revision of every path, a change can come twice
  private revision = 0;
  private pinger: ReturnType<typeof setInterval> | null = null;
  private retry: ReturnType<typeof setTimeout> | null = null;
  private retryMs = firstRetryMs;
  private connecting: Promise<void> | null = null;

  private readonly listener: LiveListener = {
    push: (text) => this.deliver(JSON.parse(text) as RealtimeChange),
    lost: () => this.reconnect(),
    moved: () => void this.refresh().catch(() => this.reconnect()),
  };

  constructor(connection: Connection, auth: Auth) {
    this.connection = connection;
    this.auth = auth;

    // A sign in or sign out changes what this client is allowed to hear
    auth.onChange(() => {
      if (this.pinger) {
        void this.refresh().catch(() => this.reconnect());
      }
    });
  }

  // Read a value, null means that the path has none
  async get<Value = unknown>(path: string): Promise<RealtimeNode<Value> | null> {
    try {
      const answer = (await this.auth.call("realtime.get", { path }, false)) as { node: RealtimeNode<Value> };

      return answer.node;
    } catch (error) {
      if (error instanceof AnsekaiError && error.code === "path_not_found") {
        return null;
      }

      throw error;
    }
  }

  // Read the values at and under a path, next says where the following page starts
  async list(path = "", options: { after?: string; limit?: number } = {}): Promise<Page> {
    return (await this.auth.call("realtime.list", { path, ...options }, false)) as Page;
  }

  // Save a value, only a shared path takes this from a client
  async set<Value = unknown>(path: string, value: Value, options: Check = {}): Promise<RealtimeNode<Value>> {
    const answer = (await this.auth.call("realtime.set", { path, value, ...options })) as { node: RealtimeNode<Value> };

    return answer.node;
  }

  // Delete a value, it throws path_not_found if it isn't there
  async delete(path: string, options: Check = {}): Promise<void> {
    await this.auth.call("realtime.delete", { path, ...options });
  }

  // Hear what is there now and every change at and under a path, the result stops it
  subscribe<Value = unknown>(path: string, listener: (change: RealtimeChange<Value>) => void): () => void {
    const listeners = this.watches.get(path) ?? new Set<Listener>();
    const added = listener as Listener;

    listeners.add(added);
    this.watches.set(path, listeners);

    void this.start(path);

    return () => {
      listeners.delete(added);

      if (listeners.size === 0 && this.watches.get(path) === listeners) {
        this.watches.delete(path);
        this.forget(path);
      }
    };
  }

  // Stop everything, the connection goes with it
  close() {
    this.watches.clear();
    this.seen.clear();
    this.stop();
  }

  private async start(path: string) {
    try {
      await this.connect();
      await this.watch(path);
    } catch {
      this.reconnect();
    }
  }

  private connect(): Promise<void> {
    this.connecting ??= this.connection
      .live(module, this.listener)
      .then(() => {
        this.retryMs = firstRetryMs;
        this.startPing();
      })
      .finally(() => {
        this.connecting = null;
      });

    return this.connecting;
  }

  private startPing() {
    if (this.pinger) {
      return;
    }

    this.pinger = setInterval(() => void this.ping(), this.connection.protocolOf(module) === "udp" ? udpPingMs : pingMs);

    // A quiet subscription must not keep Node alive by itself
    (this.pinger as { unref?: () => void }).unref?.();
  }

  // Keeps the player status fresh on the server, and shows changes that a lost packet took away
  private async ping() {
    try {
      const answer = (await this.auth.call("realtime.ping", {}, false)) as { revision: number };

      if (answer.revision !== this.revision) {
        await this.catchUp();
      }
    } catch (error) {
      // A refusal comes from a server that works, only silence means that the road is gone
      if (error instanceof AnsekaiError && (error.code === "timeout" || error.code === "network_error")) {
        this.connection.drop(module);
      }
    }
  }

  private async catchUp() {
    const missed = (await this.auth.call("realtime.sync", { since: this.revision }, false)) as Missed;

    if (missed.reset) {
      await this.refresh();
      return;
    }

    for (const change of missed.changes) {
      this.deliver(change);
    }

    this.revision = missed.revision;
  }

  // Tell the server every listen again and show what changed in between
  private async refresh() {
    for (const path of this.watches.keys()) {
      await this.watch(path);
    }
  }

  private async watch(path: string) {
    let page = (await this.auth.call("realtime.subscribe", { path }, false)) as Snapshot;
    const { revision } = page;
    const present = new Set<string>();

    for (;;) {
      for (const node of page.entries) {
        present.add(node.path);
        this.deliver({ path: node.path, value: node.value, deleted: false, revision: node.version });
      }

      if (!page.next) {
        break;
      }

      page = { ...(await this.list(path, { after: page.next })), revision };
    }

    // What this client knew and the server doesn't have anymore was deleted while it was away
    for (const known of [...this.seen.keys()]) {
      if (covers(path, known) && !present.has(known)) {
        this.deliver({ path: known, value: null, deleted: true, revision });
      }
    }

    this.revision = Math.max(this.revision, revision);
  }

  private deliver(change: RealtimeChange) {
    if ((this.seen.get(change.path) ?? 0) >= change.revision) {
      return;
    }

    this.seen.set(change.path, change.revision);

    for (const [path, listeners] of this.watches) {
      if (covers(path, change.path)) {
        for (const listener of [...listeners]) {
          listener(change);
        }
      }
    }
  }

  private forget(path: string) {
    if (this.watches.size === 0) {
      this.seen.clear();
      this.stop();
      return;
    }

    void this.auth.call("realtime.unsubscribe", { path }, false).catch(() => {});
  }

  private stop() {
    if (this.pinger) {
      clearInterval(this.pinger);
      this.pinger = null;
    }

    if (this.retry) {
      clearTimeout(this.retry);
      this.retry = null;
    }

    this.connection.release(module);
  }

  // Waits longer after every failure, a server that comes back isn't hit by all clients at once
  private reconnect() {
    if (this.retry || this.watches.size === 0) {
      return;
    }

    const wait = this.retryMs * (0.5 + Math.random() / 2);

    this.retryMs = Math.min(this.retryMs * 2, lastRetryMs);

    this.retry = setTimeout(() => {
      this.retry = null;

      void this.connect()
        .then(() => this.refresh())
        .catch(() => this.reconnect());
    }, wait);

    (this.retry as { unref?: () => void }).unref?.();
  }
}
