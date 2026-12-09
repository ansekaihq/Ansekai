"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import { authMethods } from "@/lib/modules";

import styles from "../game.module.css";

type SignInMethodsProps = {
  gameId: string;
  methods: { emailPassword: boolean; guest: boolean; google: boolean };
};

export function SignInMethods({ gameId, methods }: SignInMethodsProps) {
  const router = useRouter();
  const [active, setActive] = useState([...(methods.emailPassword ? ["email_password"] : []), ...(methods.google ? ["google"] : []), ...(methods.guest ? ["guest"] : [])]);
  const [adding, setAdding] = useState(false);
  const [removing, setRemoving] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);

  async function save(method: string, enabled: boolean) {
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/auth-method", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, method, enabled }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      setActive(enabled ? [...active, method] : active.filter((item) => item !== method));
      setAdding(false);
      setRemoving(null);
      router.refresh();
    } catch {
      setError(true);
    }

    setPending(false);
  }

  const activeMethods = authMethods.filter((method) => active.includes(method.id));
  const otherMethods = authMethods.filter((method) => !active.includes(method.id));

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Methods</h2>

        {otherMethods.length > 0 && (
          <button className="button" type="button" aria-expanded={adding} onClick={() => setAdding(!adding)}>
            {adding ? "Cancel" : "Add method"}
          </button>
        )}
      </div>

      <div className={`${styles.reveal} ${adding ? styles.revealOpen : ""}`}>
        <div>
          <ul className={styles.options}>
            {otherMethods.map((method) => (
              <li key={method.id}>
                <button type="button" disabled={!method.ready || pending} onClick={() => save(method.id, true)}>
                  <b>{method.label}</b>
                  <small>{method.text}</small>
                  {!method.ready && <em>Coming soon</em>}
                </button>
              </li>
            ))}
          </ul>
        </div>
      </div>

      {activeMethods.length === 0 ? (
        <p className={styles.none}>No active methods. Players can&apos;t sign in until you add one.</p>
      ) : (
        <ul className={styles.methods}>
          {activeMethods.map((method) => (
            <li key={method.id} className={styles.row}>
              <span>
                <b>{method.label}</b>
                <small>{method.text}</small>
              </span>

              {removing === method.id ? (
                <span className={styles.confirm}>
                  <button type="button" disabled={pending} onClick={() => save(method.id, false)}>
                    Remove
                  </button>
                  <button type="button" disabled={pending} onClick={() => setRemoving(null)}>
                    Keep
                  </button>
                </span>
              ) : (
                <button className={styles.remove} type="button" onClick={() => setRemoving(method.id)}>
                  Remove
                </button>
              )}
            </li>
          ))}
        </ul>
      )}

      {removing && <p className={styles.warning}>Players won&apos;t be able to sign in with this method. Their accounts stay.</p>}
      {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
