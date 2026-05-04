import "server-only";

import { cookies } from "next/headers";

import type { PlanId } from "@/lib/site-data";

export type User = {
  id: string;
  email: string;
  displayName: string;
  plan: PlanId;
  gameLimit: number | null; // Null means no limit
};

export type Game = {
  id: string;
  name: string;
  genre: string;
  createdAt: string;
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
