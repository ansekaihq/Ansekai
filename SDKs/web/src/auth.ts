import { AnteikuError } from "./errors.js";
import { request, type HttpOptions } from "./http.js";
import type { SessionStorage } from "./storage.js";

export type Player = {
  id: string;
  email: string;
};

type Session = {
  token: string;
  player: Player;
};

type SignedIn = Session;
type AuthListener = (player: Player | null) => void;

// The Auth module, one instance belongs to one game
export class Auth {
  private readonly http: HttpOptions;
  private readonly storage: SessionStorage;
  private readonly storageKey: string;
  private readonly listeners = new Set<AuthListener>();
  private session: Session | null = null;
  private restoring: Promise<void> | null = null;

  constructor(http: HttpOptions, storage: SessionStorage) {
    this.http = http;
    this.storage = storage;
    this.storageKey = `anteiku.${http.gameKey}.session`;
  }

  // Create a player and sign them in
  async register(email: string, password: string): Promise<Player> {
    return this.start(await request<SignedIn>(this.http, "/api/players/register", { method: "POST", body: { email, password } }));
  }

  // Sign a player in
  async login(email: string, password: string): Promise<Player> {
    return this.start(await request<SignedIn>(this.http, "/api/players/login", { method: "POST", body: { email, password } }));
  }

  // Sign out, the player is gone from this device even if the server can't be reached
  async logout(): Promise<void> {
    await this.restore();

    const token = this.session?.token;

    await this.finish();

    if (token) {
      await request(this.http, "/api/players/logout", { method: "POST", token, body: {} });
    }
  }

  // Ask the server who is signed in, an expired session ends here
  async me(): Promise<Player | null> {
    await this.restore();

    if (!this.session) {
      return null;
    }

    try {
      const answer = await request<{ player: Player }>(this.http, "/api/players/me", { method: "GET", token: this.session.token });

      return answer.player;
    } catch (error) {
      if (error instanceof AnteikuError && error.code === "not_signed_in") {
        await this.finish();
        return null;
      }

      throw error;
    }
  }

  // The player of this device without asking the server, it stays null until a saved session is read
  get currentPlayer(): Player | null {
    return this.session?.player ?? null;
  }

  // The token that other modules send, null if nobody is signed in
  async token(): Promise<string | null> {
    await this.restore();

    return this.session?.token ?? null;
  }

  // Call the function now and on every sign in and sign out, the result stops it
  onChange(listener: AuthListener): () => void {
    this.listeners.add(listener);

    void this.restore().then(() => {
      if (this.listeners.has(listener)) {
        listener(this.currentPlayer);
      }
    });

    return () => {
      this.listeners.delete(listener);
    };
  }

  private async start(session: Session): Promise<Player> {
    await this.restore();

    this.session = { token: session.token, player: session.player };

    await this.storage.set(this.storageKey, JSON.stringify(this.session));
    this.announce();

    return session.player;
  }

  private async finish(): Promise<void> {
    this.session = null;

    await this.storage.remove(this.storageKey);
    this.announce();
  }

  private announce() {
    for (const listener of this.listeners) {
      listener(this.currentPlayer);
    }
  }

  // Runs once, everything that needs the session waits for this
  private restore(): Promise<void> {
    this.restoring ??= (async () => {
      const saved = await this.storage.get(this.storageKey);

      if (!saved) {
        return;
      }

      try {
        this.session = JSON.parse(saved) as Session;
      } catch {
        await this.storage.remove(this.storageKey);
      }
    })();

    return this.restoring;
  }
}
