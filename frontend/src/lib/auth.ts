import "server-only";

import { cookies } from "next/headers";

import type { PlanId } from "@/lib/site-data";

export type User = {
  id: string;
  email: string;
  displayName: string;
  plan: PlanId;
  gameLimit: number | null; // Null means no limit
  isAdmin: boolean;
  adminPath?: string; // Only the admin gets it
};

export type Game = {
  id: string;
  name: string;
  genre: string;
  createdAt: string;
};

export type ModuleMode = "http" | "websocket" | "tcp" | "udp";
export type ModuleDelivery = "reliable" | "reliable_unordered" | "sequenced" | "unreliable";
export type ModuleEncryption = "chacha20_poly1305" | "aes_256_gcm" | "aes_128_gcm" | "aes_256_gcm_siv" | "aes_128_gcm_siv" | "aria_256_gcm";
export type ModuleKeyExchange = "tls" | "ml_kem_512" | "ml_kem_768" | "ml_kem_1024";

export type RateRule = {
  scope: "ip" | "any";
  windowSeconds: number;
  maxRequests: number;
  blockSeconds: number;
};

export type ModuleToken = {
  type: "opaque" | "jwt_hs256" | "jwt_eddsa" | "paseto_v4_public";
  days: number;
  publicKey: string;
};

export type ModuleLimits = {
  rules: RateRule[];
  allow: string[];
  block: string[];
};

export type ModuleConfig = {
  mode: ModuleMode;
  delivery: ModuleDelivery;
  encryption: ModuleEncryption;
  keyExchange: ModuleKeyExchange;
  sdkAccess: boolean;
  exclusive: boolean; // Only this connection answers now
  exclusiveFrom: string | null; // When that starts, it can be later than now
  limits: ModuleLimits;
};

export type DataAccess = "private" | "public" | "server";

export type DataSettings = {
  defaultAccess?: DataAccess;
  keys?: Record<string, DataAccess>;
};

export type RealtimeAccess = "public" | "players" | "shared" | "server";

export type RealtimeSettings = {
  defaultAccess?: RealtimeAccess;
  paths?: Record<string, RealtimeAccess>;
};

export type StorageAccess = "private" | "players" | "public";

export type StorageSettings = {
  playerUploads?: boolean;
  maxFileSize?: number;
  defaultAccess?: StorageAccess;
  maxFilesPerPlayer?: number;
};

export type GameDetail = Game & {
  apiKey: string;
  modules: { auth: ModuleConfig & { token: ModuleToken }; data: ModuleConfig & { settings: DataSettings }; realtime: ModuleConfig & { settings: RealtimeSettings }; plugins: ModuleConfig; storage: ModuleConfig & { settings: StorageSettings } };
  authMethods: { emailPassword: boolean };
  sdks: string[];
};

const backendUrl = process.env.ANTEIKU_BACKEND_URL ?? "http://127.0.0.1:4000";

// Asks the backend who owns the cookie of this request
export async function getCurrentUser(): Promise<User | null> {
  const cookie = (await cookies()).toString();

  if (!cookie) {
    return null;
  }

  try {
    const response = await fetch(`${backendUrl}/api/auth/me`, {
      headers: { cookie },
      cache: "no-store",
    });

    if (!response.ok) {
      return null;
    }

    const body = (await response.json()) as { user: User };

    return body.user;
  } catch {
    return null;
  }
}

// Gets the games of the account that owns the cookie of this request
export async function getGames(): Promise<Game[]> {
  const cookie = (await cookies()).toString();

  const response = await fetch(`${backendUrl}/api/games`, {
    headers: { cookie },
    cache: "no-store",
  });

  if (!response.ok) {
    throw new Error(`Loading games failed with ${response.status}`);
  }

  const body = (await response.json()) as { games: Game[] };

  return body.games;
}

// Gets one game of the account that owns the cookie, null means that it has no such game
export async function getGame(id: string): Promise<GameDetail | null> {
  const cookie = (await cookies()).toString();

  const response = await fetch(`${backendUrl}/api/game?id=${encodeURIComponent(id)}`, {
    headers: { cookie },
    cache: "no-store",
  });

  if (response.status === 404 || response.status === 401) {
    return null;
  }

  if (!response.ok) {
    throw new Error(`Loading the game failed with ${response.status}`);
  }

  const body = (await response.json()) as { game: GameDetail };

  return body.game;
}
