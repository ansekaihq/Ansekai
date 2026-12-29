"use client";

import { useEffect, useState } from "react";

import { AppMark } from "@/components/ui/app-mark";

import styles from "./account.module.css";
import { DocsAddress } from "./docs-address";

type App = {
  client: string;
  name: string;
  uri: string;
  logo: string; // What the program sent when it registered, empty for most
  scopes: string[];
  games: { id: string; name: string }[] | null;
  createdAt: string;
  lastUsedAt: string | null;
};

// Programs the account allowed through OAuth, like an AI assistant on the MCP server: what each may do, and a way to take it back
export function ConnectedApps({ docsAddress }: { docsAddress: string }) {
  const [apps, setApps] = useState<App[] | null>(null);
  const [removing, setRemoving] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    fetch("/api/oauth/apps")
      .then((response) => (response.ok ? response.json() : Promise.reject(new Error())))
      .then((answer: { apps: App[] }) => setApps(answer.apps))
      .catch(() => setError("Connected apps couldn't load."));
  }, []);

  async function remove(app: App) {
    setRemoving(app.client);
    setError(null);

    const response = await fetch("/api/oauth/apps/revoke", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ client: app.client }),
    }).catch(() => null);

    if (response?.ok) {
      setApps((list) => (list ?? []).filter((item) => item.client !== app.client));
    } else {
      setError(`${app.name} couldn't be disconnected, try again.`);
    }

    setRemoving(null);
  }

  return (
    <section className={styles.card} aria-label="Connected apps">
      <h2>Connected apps</h2>

      {apps === null && !error && <p className={styles.note}>Loading...</p>}
      {apps?.length === 0 && <p className={styles.note}>No app is connected. AI assistants like Claude Code or Cursor show up here once you connect them to Ansekai.</p>}

      {apps && apps.length > 0 && (
        <div className={styles.apps}>
          {apps.map((app) => (
            <div key={app.client} className={styles.row}>
              <AppMark name={app.name} logo={app.logo} size="small" />
              <span className={styles.app}>
                <b>{app.name}</b>
                <small>
                  {app.games ? app.games.map((game) => game.name).join(", ") || "No games" : "Every game"} · {app.scopes.join(", ")}
                </small>
                <small>{app.lastUsedAt ? `Last used ${new Date(app.lastUsedAt).toLocaleString()}` : "Not used yet"}</small>
              </span>
              <button type="button" className={styles.quiet} onClick={() => remove(app)} disabled={removing === app.client}>
                {removing === app.client ? "Disconnecting..." : "Disconnect"}
              </button>
            </div>
          ))}
        </div>
      )}

      {error && <p className={styles.problem}>{error}</p>}

      <DocsAddress address={docsAddress} />
    </section>
  );
}
