// Where a signed in player waits for the next visit, reads and writes can also be async
export type SessionStorage = {
  get(key: string): string | null | Promise<string | null>;
  set(key: string, value: string): void | Promise<void>;
  remove(key: string): void | Promise<void>;
};

export function memoryStorage(): SessionStorage {
  const values = new Map<string, string>();

  return {
    get: (key) => values.get(key) ?? null,
    set: (key, value) => {
      values.set(key, value);
    },
    remove: (key) => {
      values.delete(key);
    },
  };
}

// Private windows can refuse localStorage, then the session only lives in memory
export function browserStorage(): SessionStorage {
  const fallback = memoryStorage();

  try {
    const storage = globalThis.localStorage;
    const probe = "ansekai.probe";

    storage.setItem(probe, "1");
    storage.removeItem(probe);

    return {
      get: (key) => storage.getItem(key),
      set: (key, value) => storage.setItem(key, value),
      remove: (key) => storage.removeItem(key),
    };
  } catch {
    return fallback;
  }
}
