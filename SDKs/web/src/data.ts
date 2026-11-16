import type { Auth } from "./auth.js";
import { AnsekaiError } from "./errors.js";

export type DataAccess = "private" | "public" | "server";

export type DataEntry<Value = unknown> = {
  key: string;
  value: Value;
  version: number; // Goes up with every write
  updatedAt: string;
  access: DataAccess;
};

type Target = { playerId?: string }; // Another player, only public keys answer
type Check = { version?: number }; // Refuses the write if the key changed, zero means that it must not exist

// The Player Data module, every call belongs to the signed in player
export class Data {
  private readonly auth: Auth;

  constructor(auth: Auth) {
    this.auth = auth;
  }

  // Read a key, null means that it isn't there
  async get<Value = unknown>(key: string, options: Target = {}): Promise<DataEntry<Value> | null> {
    try {
      return await this.entry<Value>("data.get", { key, ...options });
    } catch (error) {
      if (error instanceof AnsekaiError && error.code === "key_not_found") {
        return null;
      }

      throw error;
    }
  }

  // Read every key that this player can see
  async list(options: Target = {}): Promise<DataEntry[]> {
    const answer = (await this.auth.call("data.list", options)) as { entries: DataEntry[] };

    return answer.entries;
  }

  // Save a value, anything that JSON can hold
  set<Value = unknown>(key: string, value: Value, options: Check = {}): Promise<DataEntry<Value>> {
    return this.entry<Value>("data.set", { key, value, ...options });
  }

  // Delete a key, it throws key_not_found if it isn't there
  async delete(key: string, options: Check = {}): Promise<void> {
    await this.auth.call("data.delete", { key, ...options });
  }

  // Add to a number in one step, a missing key starts from zero
  increment(key: string, by = 1): Promise<DataEntry<number>> {
    return this.entry<number>("data.increment", { key, by });
  }

  private async entry<Value>(method: string, params: Record<string, unknown>): Promise<DataEntry<Value>> {
    const answer = (await this.auth.call(method, params)) as { entry: DataEntry<Value> };

    return answer.entry;
  }
}
