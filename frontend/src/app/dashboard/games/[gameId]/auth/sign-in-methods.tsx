"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "../game.module.css";

type SignInMethodsProps = {
  gameId: string;
  emailPassword: boolean;
};

export function SignInMethods({ gameId, emailPassword }: SignInMethodsProps) {
  const router = useRouter();
  const [enabled, setEnabled] = useState(emailPassword);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);

  async function toggle() {
    const next = !enabled;

    setEnabled(next);
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/auth-method", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, method: "email_password", enabled: next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      router.refresh();
    } catch {
      setEnabled(!next);
      setError(true);
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <h2>Sign-in methods</h2>

      <div className={styles.row}>
        <span>
          <b>Email and password</b>
          <small>Players sign up with an email address and a password.</small>
        </span>

        <button className={styles.toggle} type="button" role="switch" aria-checked={enabled} aria-label="Email and password" disabled={pending} onClick={toggle}>
          <i />
        </button>
      </div>

      {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
