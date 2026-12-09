"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "../game.module.css";

type GoogleClientsProps = {
  gameId: string;
  clients: string[];
};

const maxClients = 10;
const clientPattern = /^[A-Za-z0-9._-]+\.apps\.googleusercontent\.com$/;

// Google makes an ID token for one OAuth client, every platform of a game has its own: web, Android, iOS
export function GoogleClients({ gameId, clients: savedClients }: GoogleClientsProps) {
  const router = useRouter();
  const [clients, setClients] = useState(savedClients);
  const [typed, setTyped] = useState("");
  const [removing, setRemoving] = useState<string | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);

  const id = typed.trim();
  const valid = clientPattern.test(id) && id.length <= 200;

  async function save(next: string[]) {
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/google-clients", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, clientIds: next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      setClients(next);
      setTyped("");
      setRemoving(null);
      router.refresh();
    } catch {
      setError(true);
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Google clients</h2>
      </div>

      <p className={styles.hint}>
        The OAuth client IDs from Google Cloud Console, one for each platform your game runs on. The game signs in to Google with the client of its platform and sends the ID token. Tokens made for other clients are refused.
      </p>

      {clients.length === 0 ? (
        <p className={styles.none}>No clients yet. Players can&apos;t sign in with Google until you add one.</p>
      ) : (
        <ul className={styles.methods}>
          {clients.map((client) => (
            <li key={client} className={styles.row}>
              <span>
                <b className={styles.clientId}>{client}</b>
              </span>

              {removing === client ? (
                <span className={styles.confirm}>
                  <button type="button" disabled={pending} onClick={() => save(clients.filter((item) => item !== client))}>
                    Remove
                  </button>
                  <button type="button" disabled={pending} onClick={() => setRemoving(null)}>
                    Keep
                  </button>
                </span>
              ) : (
                <button className={styles.remove} type="button" onClick={() => setRemoving(client)}>
                  Remove
                </button>
              )}
            </li>
          ))}
        </ul>
      )}

      {removing && <p className={styles.warning}>Players on the platform of this client won&apos;t be able to sign in with Google. Their accounts stay.</p>}

      {clients.length < maxClients && (
        <form
          className={styles.clientAdd}
          onSubmit={(event) => {
            event.preventDefault();

            if (valid && !clients.includes(id)) {
              save([...clients, id]);
            }
          }}
        >
          <input
            aria-label="Client ID"
            placeholder="1234-abcd.apps.googleusercontent.com"
            value={typed}
            spellCheck={false}
            onChange={(event) => {
              setTyped(event.target.value);
              setError(false);
            }}
          />
          <button className="button" type="submit" disabled={pending || !valid || clients.includes(id)}>
            Add client
          </button>
        </form>
      )}

      {id && !valid && <p className={styles.warning}>A client ID ends with .apps.googleusercontent.com.</p>}
      {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
    </section>
  );
}
