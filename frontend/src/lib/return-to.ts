// Where a sign in goes on to: only the consent page of a program, anything else would let a link send people to any page
export const returnKey = "ansekai-return";

export function safeReturn(value: string | null | undefined): string | null {
  return value && /^\/connect\?request=[0-9a-f-]{36}$/.test(value) ? value : null;
}

// Kept in the tab while the sign in goes through Google and back, taken once
export function takeReturn(): string | null {
  try {
    const value = safeReturn(sessionStorage.getItem(returnKey));

    sessionStorage.removeItem(returnKey);

    return value;
  } catch {
    return null;
  }
}
