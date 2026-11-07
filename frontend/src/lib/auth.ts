import "server-only";

import { cookies } from "next/headers";

export type User = {
  id: string;
  email: string;
  displayName: string;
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
