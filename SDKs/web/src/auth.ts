import { AnsekaiError } from "./errors.js";
import type { SessionStorage } from "./storage.js";
import type { Call, Connection } from "./transport.js";

export type Player = {
  id: string;
  email: string | null; // Null for a guest
  guest: boolean;
};

type Session = {
  token: string;
  player: Player;
  expiresAt: string | null; // Null means that the session never ends
};

type SignedIn = Session;
type AuthListener = (player: Player | null) => void;

// The Auth module, one instance belongs to one game
export class Auth {
  private readonly connection: Connection;
  private readonly storage: SessionStorage;
  private readonly storageKey: string;
  private readonly listeners = new Set<AuthListener>();
  private session: Session | null = null;
  private restoring: Promise<void> | null = null;

  constructor(connection: Connection, gameKey: string, storage: SessionStorage) {
    this.connection = connection;
    this.storage = storage;
    this.storageKey = `ansekai.${gameKey}.session`;
  }

  // Create a player and sign them in
  async register(email: string, password: string): Promise<Player> {
    return this.start((await this.connection.send({ method: "auth.register", params: { email, password } })) as SignedIn);
  }

  // Sign a player in
  async login(email: string, password: string): Promise<Player> {
    return this.start((await this.connection.send({ method: "auth.login", params: { email, password } })) as SignedIn);
  }

  // Start without an account, the game must have guests on, the session stays on this device like any other
  async guest(): Promise<Player> {
    return this.start((await this.connection.send({ method: "auth.guest", params: {} })) as SignedIn);
  }

  // Give the guest of this device an email and a password, it keeps its id and everything it saved
  async upgrade(email: string, password: string): Promise<Player> {
    const answer = (await this.call("auth.upgrade", { email, password })) as { player: Player };

    if (this.session) {
      this.session = { ...this.session, player: answer.player };

      await this.storage.set(this.storageKey, JSON.stringify(this.session));
      this.announce();
    }

    return answer.player;
  }

  // Sign out, the player is gone from this device even if the server can't be reached
  async logout(): Promise<void> {
    await this.restore();

    const token = this.session?.token;

    await this.finish();

    if (token) {
      await this.connection.send({ method: "auth.logout", token });
    }
  }

  // Ask the server who is signed in, it throws token_expired once when the time of the session is over
  async me(): Promise<Player | null> {
    await this.restore();

    if (!this.session) {
      return null;
    }

    try {
      const answer = (await this.connection.send({ method: "auth.me", token: this.session.token })) as { player: Player };

      return answer.player;
    } catch (error) {
      if (error instanceof AnsekaiError && (error.code === "not_signed_in" || error.code === "token_expired")) {
        await this.finish();

        if (error.code === "not_signed_in") {
          return null;
        }
      }

      throw error;
    }
  }

  // The player of this device without asking the server, it stays null until a saved session is read
  get currentPlayer(): Player | null {
    return this.session?.player ?? null;
  }

  // When the session ends, null if it never ends or nobody is signed in
  get expiresAt(): Date | null {
    return this.session?.expiresAt ? new Date(this.session.expiresAt) : null;
  }

  // The token that other modules send, null if nobody is signed in
  async token(): Promise<string | null> {
    await this.restore();

    return this.session?.token ?? null;
  }

  // Other modules call through here, a session that the server ended is gone everywhere
  async call(method: string, params: Record<string, unknown>, needsPlayer = true, road: Pick<Call, "lane" | "onLane"> = {}): Promise<unknown> {
    const token = await this.token();

    if (!token && needsPlayer) {
      throw new AnsekaiError("not_signed_in");
    }

    try {
      return await this.connection.send({ method, params, token: token ?? undefined, ...road });
    } catch (error) {
      if (error instanceof AnsekaiError && (error.code === "not_signed_in" || error.code === "token_expired")) {
        await this.finish();
      }

      throw error;
    }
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

    this.session = { token: session.token, player: session.player, expiresAt: session.expiresAt };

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
