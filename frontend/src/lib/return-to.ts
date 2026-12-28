import { codeShape, slugShape } from "@/lib/jams";

// Where a sign in goes on to: the consent page of a program, the page of a game jam and the jams of the panel.
// Anything else would let a link send people to any page
export const returnKey = "ansekai-return";

const safe = [
  /^\/connect\?request=[0-9a-f-]{36}$/,
  new RegExp(`^/jam/(?<jam>${slugShape})(?:\\?code=(?<code>${codeShape}))?$`),
  new RegExp(`^/dashboard/jams(?:\\?jam=(?<jam>${slugShape})(?:&code=(?<code>${codeShape}))?)?$`),
];

export function safeReturn(value: string | null | undefined): string | null {
  return value && safe.some((shape) => shape.test(value)) ? value : null;
}

// The jam a sign up came for, with its code. Without a code it is a sign up like any other
export function invitation(value: string | null): { jam: string; jamCode: string } | null {
  for (const shape of value ? safe : []) {
    const { jam, code } = shape.exec(value as string)?.groups ?? {};

    if (jam && code) {
      return { jam, jamCode: code };
    }
  }

  return null;
}

// A look at what is kept, a sign in that failed at Google comes back without it in the address
export function keptReturn(): string | null {
  try {
    return safeReturn(sessionStorage.getItem(returnKey));
  } catch {
    return null;
  }
}

// Kept in the tab while the sign in goes through Google and back, taken once
export function takeReturn(): string | null {
  const value = keptReturn();

  try {
    sessionStorage.removeItem(returnKey);
  } catch {}

  return value;
}
