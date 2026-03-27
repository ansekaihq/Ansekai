"use client";

import { useState } from "react";

import type { ModuleToken } from "@/lib/auth";
import { tokenTypes } from "@/lib/modules";

import styles from "../game.module.css";

type TokenSettingsProps = {
  gameId: string;
  token: ModuleToken;
  onSaved: () => void;
};

export function TokenSettings({ gameId, token, onSaved }: TokenSettingsProps) {
  const [type, setType] = useState(token.type);
  const [days, setDays] = useState(token.days);
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "invalid" | "failed" | null>(null);

  const usesPublicKey = type === "jwt_eddsa" || type === "paseto_v4_public";

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch("/api/game/tokens", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, type, days }),
      });

      if (response.ok) {
        setStatus("saved");
        onSaved();
      } else {
        setStatus(response.status === 400 ? "invalid" : "failed");
      }
    } catch {
      setStatus("failed");
    }

    setPending(false);
  }

  return (
    <>
      <p className={styles.hint}>What players keep after they sign in. New sign ins use this, tokens that are already out keep their type and end date.</p>

      <div className={styles.deliveries} role="radiogroup" aria-label="Token type">
        {tokenTypes.map((item) => (
          <button
            key={item.id}
            type="button"
            role="radio"
            aria-checked={item.id === type}
            onClick={() => {
              setType(item.id);
              setStatus(null);
            }}
          >
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <label className={styles.days}>
        <span>Tokens end after</span>
        <input
          type="number"
          min={0}
          max={3650}
          value={days}
          onChange={(event) => {
            setDays(event.target.valueAsNumber);
            setStatus(null);
          }}
        />
        <span>days</span>
        <small>{days === 0 ? "Tokens never end, only sign out or Reset Sessions stops them." : "0 means never."}</small>
      </label>

      <div className={`${styles.reveal} ${usesPublicKey ? styles.revealOpen : ""}`}>
        <div>
          <h4 className={styles.subgroup}>Public key</h4>
          <code className={styles.key}>{token.publicKey}</code>
        </div>
      </div>

      <div className={styles.tokenSave}>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save tokens"}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "invalid" && <span className={styles.error}>Use 0 to 3650 days.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </>
  );
}
