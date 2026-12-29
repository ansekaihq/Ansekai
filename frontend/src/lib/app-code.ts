// Each code of the authenticator app works once, and the next one is up to half a minute away. The one that was used last is remembered in this tab,
// also over a reload, so typing it again is told at once and costs no try. It is worth nothing any more by then

const place = "ansekai-app-code";
const life = 90_000; // Milliseconds the server would still know it as a code that was used

type Spent = { code: string; at: number };

function lastSpent(): Spent | null {
  try {
    return JSON.parse(sessionStorage.getItem(place) ?? "null") as Spent | null;
  } catch {
    return null;
  }
}

export function spendCode(typed: string) {
  const code = typed.replace(/\D/g, "");

  if (code.length !== 6) {
    return;
  }

  try {
    sessionStorage.setItem(place, JSON.stringify({ code, at: Date.now() } satisfies Spent));
  } catch {
    // Without a storage the server says it
  }
}

export function isSpent(typed: string) {
  const last = lastSpent();

  return last !== null && last.code === typed.replace(/\D/g, "") && Date.now() - last.at < life;
}

// The app shows a new code every 30 seconds by the clock
export const secondsToNextCode = (now = Date.now()) => 30 - (Math.floor(now / 1000) % 30);
