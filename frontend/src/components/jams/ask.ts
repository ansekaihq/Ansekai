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
  removed: "This account was taken out of the jam and can't join it again.",
  wrong_code: "That code isn't right. Take the one from the link on the page of the jam, small letters and missing dashes are fine.",
  account_suspended: "Your account is suspended, it can't join a jam.",
  not_signed_in: "You were signed out.",
  offline: "Can't reach the server. Check your connection.",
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
