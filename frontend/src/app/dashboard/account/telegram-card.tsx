"use client";

import { useCallback, useEffect, useState } from "react";

import styles from "./account.module.css";

type Telegram = { available: boolean; linked: boolean; username: string; linkedAt: string | null };

// The Telegram of the account: Ansekai tells there what was picked on the Balance page, more will follow
// Linking opens the bot with a code, the card looks again until the bot linked the chat
export function TelegramCard() {
  const [state, setState] = useState<Telegram | null>(null);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);

  const load = useCallback(async () => {
    const response = await fetch("/api/account/telegram", { cache: "no-store" }).catch(() => null);
    const body = response?.ok ? ((await response.json()) as Telegram) : null;

    setState(body);
    return body;
  }, []);

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  async function link() {
    setPending(true);
    setProblem(null);

    const response = await fetch("/api/account/telegram/link", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" }).catch(() => null);
    const body = (await response?.json().catch(() => null)) as { url?: string } | null;

    if (!response?.ok || !body?.url) {
      setProblem("Telegram can't be reached right now. Try again in a moment.");
      setPending(false);
      return;
    }

    window.open(body.url, "_blank", "noopener");

    // The code lives ten minutes, the card waits for the bot as long
    const started = Date.now();
    const look = async () => {
      const now = await load();

      if (now?.linked || Date.now() - started > 600_000) {
        setPending(false);
        return;
      }

      window.setTimeout(() => void look(), 2000);
    };

    void look();
  }

  async function unlink() {
    setPending(true);
    await fetch("/api/account/telegram/unlink", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" }).catch(() => null);
    await load();
    setPending(false);
  }

  // A server whose admin set no bot has nothing to link
  if (!state?.available) {
    return null;
  }

  return (
    <section className={styles.card} aria-label="Telegram">
      <h2>Telegram</h2>

      <div className={styles.row}>
        <span className={styles.app}>
          <b>{state.linked ? (state.username ? `@${state.username}` : "Linked") : "Not linked"}</b>
          <small>{state.linked ? "Notifications you pick come here too." : "Get the notifications of your account in Telegram, next to your email."}</small>
        </span>

        {state.linked ? (
          <button type="button" className={styles.quiet} onClick={() => void unlink()} disabled={pending}>
            Unlink
          </button>
        ) : (
          <button type="button" className={styles.primary} onClick={() => void link()} disabled={pending}>
            {pending ? "Waiting for Telegram..." : "Link Telegram"}
          </button>
        )}
      </div>

      {pending && !state.linked && <p className={styles.note}>Press Start in the chat Telegram opened. This page updates once it is linked.</p>}
      {problem && <p className={styles.problem}>{problem}</p>}
    </section>
  );
}
