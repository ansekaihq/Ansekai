import "server-only";

import { cookies, headers } from "next/headers";
import { redirect } from "next/navigation";

import type { Billing } from "@/lib/billing";
import type { Costs } from "@/lib/costs";
import type { CustomPlan, GameJams, JamPlace, Jams, PublicJam } from "@/lib/jams";
import type { OwnPlan } from "@/lib/plans";
import { backendHeaders, backendUrl, fetchJam } from "@/lib/site-fetch";

export type User = {
  id: string;
  email: string;
  displayName: string;
  avatar: string | null; // The address of the picture of the account, it changes with the picture
  plan: string; // "unlimited" when the admin lifted every limit for everyone
  planInfo?: OwnPlan | null; // Its name and price, see ownPlan in lib/plans
  custom?: CustomPlan | null; // Game jams give it more than its plan
  gameLimit: number | null; // With the places of its game jams, null means no limit
  jamPlaces?: JamPlace[]; // Those of its jams that hold no game yet
  isAdmin: boolean;
  adminPath?: string; // Only the admin gets it
  lockedGames: number; // Games over the game limit of the plan, stopped until the plan has room again
  lockedByPayment: boolean; // The last subscription ended after a payment that failed, not by a cancel
  paymentFailed: boolean; // Paddle couldn't take the payment of a subscription
  hold: { status: "suspended" | "banned"; until: string | null } | null; // The admin held the account, until null means for good
  hasPassword?: boolean; // Only /api/auth/me tells it, an account of Google alone has none
};

export type Game = {
  id: string;
  name: string;
  locked?: boolean; // Over the game limit: stopped, its settings can't change
  jam?: string | null; // The name of the game jam it is for
  createdAt: string;
  region: string; // Picked once, the game stays on a server of it
  down: boolean; // The server that holds it stopped answering
  pending: boolean; // Its server didn't take it yet, the main keeps trying for a while
};

// Probe is a healthy server of the region to time a ping to, empty means the site itself and null that none answers
export type Region = { name: string; servers: number; healthy: number; probe: string | null };

export type ModuleMode = "http" | "websocket" | "webtransport" | "tcp" | "udp";
export type ModuleDelivery = "reliable" | "reliable_unordered" | "sequenced" | "unreliable";
export type ModuleEncryption = "chacha20_poly1305" | "aes_256_gcm" | "aes_128_gcm" | "aes_256_gcm_siv" | "aes_128_gcm_siv" | "aria_256_gcm";
export type ModuleKeyExchange = "tls" | "ml_kem_512" | "ml_kem_768" | "ml_kem_1024";
export type BrowserMode = "webtransport" | "websocket";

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
  browser: BrowserMode[]; // What a browser takes while the module is on TCP or UDP, in the order it tries them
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

// The road of the bytes of files, auto picks it from the connection of storage
export type FileRoad = "auto" | "http" | "websocket" | "webtransport";

export type StorageSettings = {
  playerUploads?: boolean;
  maxFileSize?: number;
  defaultAccess?: StorageAccess;
  maxFilesPerPlayer?: number;
  fileRoad?: FileRoad; // Where the bytes of files go, auto follows the connection of the module
};

export type GameDetail = Omit<Game, "jam"> & GameJams & {
  apiKey: string;
  modules: { auth: ModuleConfig & { token: ModuleToken }; data: ModuleConfig & { settings: DataSettings }; realtime: ModuleConfig & { settings: RealtimeSettings }; plugins: ModuleConfig; storage: ModuleConfig & { settings: StorageSettings }; cache: ModuleConfig; content: ModuleConfig };
  authMethods: { emailPassword: boolean; guest: boolean; guestDays: number; google: boolean; googleClients: string[] }; // Guests not seen for guestDays go, 0 keeps them
  sdks: string[];
};

// The cookie of the request and the visitor the custom server named, with the secret that makes the backend believe it
async function backendRequest(): Promise<Record<string, string>> {
  return { cookie: (await cookies()).toString(), ...backendHeaders((await headers()).get("x-ansekai-client")) };
}

// Asks the backend who owns the cookie of this request
export async function getCurrentUser(): Promise<User | null> {
  const cookie = (await cookies()).toString();

  if (!cookie) {
    return null;
  }

  try {
    const response = await fetch(`${backendUrl}/api/auth/me`, {
      headers: await backendRequest(),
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

// The subscription of the account and what the server sells through Paddle, payments are off when it has no Paddle
export async function getBilling(): Promise<Billing> {
  try {
    const response = await fetch(`${backendUrl}/api/billing`, { headers: await backendRequest(), cache: "no-store" });

    return response.ok ? ((await response.json()) as Billing) : { enabled: false };
  } catch {
    return { enabled: false };
  }
}

// What the games of the account cost in the month that runs. Null when it can't be told right now
export async function getCosts(): Promise<Costs | null> {
  try {
    const response = await fetch(`${backendUrl}/api/costs`, { headers: await backendRequest(), cache: "no-store" });

    return response.ok ? ((await response.json()) as Costs) : null;
  } catch {
    return null;
  }
}

// The game jams this account can join or is in. Null when they can't be told right now
export async function getJams(): Promise<Jams | null> {
  try {
    const response = await fetch(`${backendUrl}/api/jams`, { headers: await backendRequest(), cache: "no-store" });

    return response.ok ? ((await response.json()) as Jams) : null;
  } catch {
    return null;
  }
}

// One jam as everybody sees it. Null means that there is no such jam, undefined that it can't be told right now
export async function getJam(slug: string): Promise<PublicJam | null | undefined> {
  return fetchJam(slug, (await headers()).get("x-ansekai-client"));
}

export type PlanRequest = {
  id: string;
  kind: "individual" | "company";
  name: string;
  company: string;
  plan: string;
  purpose: string;
  message: string;
  status: "pending" | "approved" | "rejected";
  createdAt: string;
  decidedAt: string | null;
};

// Whether the form that asks the admin for a plan is open, and the latest request of the account
export async function getPlanRequest(): Promise<{ open: boolean; request: PlanRequest | null }> {
  try {
    const response = await fetch(`${backendUrl}/api/plan-requests`, { headers: await backendRequest(), cache: "no-store" });

    return response.ok ? ((await response.json()) as { open: boolean; request: PlanRequest | null }) : { open: false, request: null };
  } catch {
    return { open: false, request: null };
  }
}

// Gets the games of the account that owns the cookie of this request
export async function getGames(): Promise<Game[]> {
  const response = await fetch(`${backendUrl}/api/games`, {
    headers: await backendRequest(),
    cache: "no-store",
  });

  if (!response.ok) {
    throw new Error(`Loading games failed with ${response.status}`);
  }

  const body = (await response.json()) as { games: Game[] };

  return body.games;
}

// Every region with a server that takes new games, a new game opens on a server of the one it picks. Not open says that there is none anywhere
export async function getRegions(): Promise<{ regions: Region[]; default: string; open?: boolean }> {
  const response = await fetch(`${backendUrl}/api/regions`, { headers: await backendRequest(), cache: "no-store" });

  if (!response.ok) {
    return { regions: [], default: "" };
  }

  return (await response.json()) as { regions: Region[]; default: string; open?: boolean };
}

// Gets one game of the account that owns the cookie, null means that it has no such game
export async function getGame(id: string): Promise<GameDetail | null> {
  const response = await fetch(`${backendUrl}/api/game?id=${encodeURIComponent(id)}`, {
    headers: await backendRequest(),
    cache: "no-store",
  });

  if (response.status === 404 || response.status === 401) {
    return null;
  }

  // The server of the game is down or didn't take it yet, its pages wait on one page that says so
  if (response.status === 503) {
    redirect(`/dashboard/games/${encodeURIComponent(id)}/down`);
  }

  if (!response.ok) {
    throw new Error(`Loading the game failed with ${response.status}`);
  }

  const body = (await response.json()) as { game: GameDetail };

  return body.game;
}

// A program waiting on the consent page: who it is, what it asks for and the games of the user who decides
export type OAuthRequest = {
  client: { name: string; uri: string; logo: string; redirectHost: string };
  scopes: string[];
  games: { id: string; name: string }[];
  previous: { scopes: string[]; games: string[] | null } | null;
  user: { email: string; name: string };
};

export async function getOAuthRequest(id: string): Promise<OAuthRequest | null> {
  const cookie = (await cookies()).toString();

  if (!cookie || !/^[0-9a-f-]{36}$/.test(id)) {
    return null;
  }

  const response = await fetch(`${backendUrl}/api/oauth/request?id=${id}`, { headers: await backendRequest(), cache: "no-store" });

  return response.ok ? ((await response.json()) as OAuthRequest) : null;
}
