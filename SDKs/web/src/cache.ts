import type { Auth } from "./auth.js";
import { AnteikuError } from "./errors.js";

export type CacheTier = "memory" | "disk";

export type CacheEntry<Value = unknown> = {
  key: string;
  value: Value;
  tier: CacheTier;
  expiresAt: string | null; // Null when it stays until the cache needs the room
};

type Target = { shared?: boolean }; // A key of the whole game, server code writes it and players only read
type Options = {
  tier?: CacheTier; // Memory is the fastest, disk keeps more and counts against the cloud saves
  ttl?: number; // Seconds until the key is gone, up to 30 days
};

// The Cache module, nothing here survives a restart of the server, keep what matters in Player Data
export class Cache {
  private readonly auth: Auth;

  constructor(auth: Auth) {
    this.auth = auth;
  }

  // Read a key, null means that it isn't there or ran out
  async get<Value = unknown>(key: string, options: Target = {}): Promise<CacheEntry<Value> | null> {
    try {
      return await this.entry<Value>("cache.get", { key, ...options });
    } catch (error) {
      if (error instanceof AnteikuError && error.code === "key_not_found") {
        return null;
      }

      throw error;
    }
  }

  // Keep a value, anything that JSON can hold
  set<Value = unknown>(key: string, value: Value, options: Options = {}): Promise<CacheEntry<Value>> {
    return this.entry<Value>("cache.set", { key, value, ...options });
  }

  // Keep a value only when the key isn't there, false means that someone was first
  async setIfAbsent<Value = unknown>(key: string, value: Value, options: Options = {}): Promise<boolean> {
    try {
      await this.entry<Value>("cache.set", { key, value, ...options, onlyIfAbsent: true });

      return true;
    } catch (error) {
      if (error instanceof AnteikuError && error.code === "key_exists") {
        return false;
      }

      throw error;
    }
  }

  // Delete a key, false means that it wasn't there
  async delete(key: string): Promise<boolean> {
    try {
      await this.auth.call("cache.delete", { key });

      return true;
    } catch (error) {
      if (error instanceof AnteikuError && error.code === "key_not_found") {
        return false;
      }

      throw error;
    }
  }

  // Add to a number in one step, a missing key starts from zero, the options only count for a new key
  increment(key: string, by = 1, options: Options = {}): Promise<CacheEntry<number>> {
    return this.entry<number>("cache.increment", { key, by, ...options });
  }

  private async entry<Value>(method: string, params: Record<string, unknown>): Promise<CacheEntry<Value>> {
    const answer = (await this.auth.call(method, params)) as { entry: CacheEntry<Value> };

    return answer.entry;
  }
}
