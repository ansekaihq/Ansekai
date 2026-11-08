"use client";

import { useState } from "react";

import type { ModuleConfig } from "@/lib/auth";

import styles from "../../game.module.css";
import { ModuleSettings } from "../../module-settings";

type OwnSettingsProps = {
  gameId: string;
  pluginId: string;
  own: boolean;
  settings: ModuleConfig;
  webSdk: boolean;
};

// A plugin follows the Plugins module until it leaves, then everything of the module is its own
export function OwnSettings({ gameId, pluginId, own: startOwn, settings: startSettings, webSdk }: OwnSettingsProps) {
  const [own, setOwn] = useState(startOwn);
  const [settings, setSettings] = useState(startSettings);
  const [pending, setPending] = useState(false);
  const [failed, setFailed] = useState(false);

  async function change(next: boolean) {
    setPending(true);
    setFailed(false);

    try {
      const response = await fetch("/api/game/plugins/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, pluginId, own: next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      setSettings(((await response.json()) as { settings: ModuleConfig }).settings);
      setOwn(next);
    } catch {
      setFailed(true);
    }

    setPending(false);
  }

  return (
    <section className={styles.sideCard}>
      <h2>Settings</h2>

      <div className={styles.row}>
        <span>
          <b>Own settings</b>
          <small>{own ? "Its connection, security, rate limit and access are its own." : "It follows the settings of the Plugins module."}</small>
        </span>

        <button className={styles.toggle} type="button" role="switch" aria-checked={own} aria-label="Own settings" disabled={pending} onClick={() => void change(!own)}>
          <i />
        </button>
      </div>

      {own ? (
        <div className={styles.ownSettings}>
          <p className={styles.hint}>They started as a copy of the module. Clients move this plugin to its connection by themselves.</p>
          {/* A new key gives the settings a fresh start after every switch */}
          <ModuleSettings key={JSON.stringify(settings)} gameId={gameId} module={`plugin:${pluginId}`} config={settings} webSdk={webSdk} />
        </div>
      ) : (
        <p className={`${styles.hint} ${styles.ownSettings}`}>Turn it on to give this plugin a connection, a rate limit or an IP list of its own.</p>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t change that. Try again.</p>}
    </section>
  );
}
