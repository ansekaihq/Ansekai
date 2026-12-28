import type { Jam } from "@/lib/jams";

export type Problem = { error: string; retryAfter: number };

// Asks the server for a change of the jams. A network that fails is a problem like any other, its name is offline
export async function ask(path: string, body: object): Promise<{ joined?: Jam["joined"]; problem?: Problem }> {
  try {
    const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    const answer = (await response.json().catch(() => ({}))) as { joined?: Jam["joined"]; error?: string; retryAfter?: number };

    return response.ok ? { joined: answer.joined } : { problem: { error: answer.error ?? "", retryAfter: answer.retryAfter ?? 0 } };
  } catch {
    return { problem: { error: "offline", retryAfter: 0 } };
  }
}

const words: Record<string, string> = {
  unknown_jam: "This jam isn't here any more.",
  jam_closed: "This jam doesn't take anybody new any more.",
  jam_over: "This jam is over.",
  jam_full: "Every place in this jam is taken.",
  itch_needed: "Sign in with itch.io first, then join.",
  itch_used: "This itch.io account is in the jam already, with another Ansekai account. Sign in to that one or use another itch.io account.",
  removed: "This account was taken out of the jam and can't join it again.",
  no_game: "We found no game of yours in this jam yet.",
  wrong_code: "That code isn't right. Copy it from the mail of the host, small letters and missing dashes are fine.",
  itch_unreachable: "itch.io doesn't answer, so we can't look for your game. Try again in a minute or use the code from the mail of the host.",
  account_suspended: "Your account is suspended, it can't join a jam.",
  in_a_jam: "This itch.io account holds your place in a jam that still runs. You can use another one once the jam is over.",
  not_signed_in: "You were signed out.",
  offline: "Can't reach the server. Check your connection.",
  // What the way over itch.io came back with
  failed: "The sign in with itch.io didn't finish. Try again.",
  taken: "That itch.io account belongs to another Ansekai account. Sign in to that one or use another itch.io account.",
  not_ready: "Signing in with itch.io isn't set up on this server yet. Try again later.",
};

function wait(seconds: number) {
  if (seconds <= 0) {
    return "a moment";
  }

  const [count, unit] = seconds < 100 ? [Math.ceil(seconds), "second"] : [Math.ceil(seconds / 60), "minute"];

  return `${count} ${unit}${count === 1 ? "" : "s"}`;
}

export function problemText({ error, retryAfter }: Problem) {
  return error === "too_many_requests" || error === "rate_limited" ? `That was many tries. Try again in ${wait(retryAfter)}.` : (words[error] ?? "Something went wrong. Try again.");
}
