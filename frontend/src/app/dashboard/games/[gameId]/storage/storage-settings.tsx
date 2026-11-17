"use client";

import { useState } from "react";

import type { FileRoad, ModuleConfig, StorageAccess, StorageSettings as Settings } from "@/lib/auth";
import { storageAccess } from "@/lib/modules";

import styles from "../game.module.css";
import { ModuleSettings } from "../module-settings";

type StorageSettingsProps = {
  gameId: string;
  webSdk: boolean;
  config: ModuleConfig & { settings: Settings };
};

const megabyte = 1000 * 1000;

const roadNames: Record<Exclude<FileRoad, "auto">, string> = { http: "HTTP", websocket: "a WebSocket of their own", webtransport: "a stream of WebTransport" };

const fileRoads: { id: FileRoad; label: string; text: string }[] = [
  { id: "auto", label: "Auto", text: "Follows the connection of storage." },
  { id: "http", label: "HTTP", text: "Every file over HTTP." },
  { id: "websocket", label: "WebSocket", text: "Each file on a WebSocket of its own." },
  { id: "webtransport", label: "WebTransport", text: "Each file on a stream of its own, WebSocket where UDP is blocked." },
];

function FileRules({ gameId, mode, settings, onSaved }: { gameId: string; mode: string; settings: Settings; onSaved: () => void }) {
  const [uploads, setUploads] = useState(settings.playerUploads ?? true);
  const [access, setAccess] = useState<StorageAccess>(settings.defaultAccess ?? "private");
  const [size, setSize] = useState(String((settings.maxFileSize ?? 10 * megabyte) / megabyte));
  const [count, setCount] = useState(String(settings.maxFilesPerPlayer ?? 100));
  const [road, setRoad] = useState<FileRoad>(settings.fileRoad ?? "auto");
  const chosen = road === "auto" ? (mode === "websocket" || mode === "webtransport" ? mode : "http") : road;
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "invalid" | "failed" | null>(null);

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch("/api/game/storage/settings", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, playerUploads: uploads, defaultAccess: access, maxFileSize: Math.round(Number(size) * megabyte), maxFilesPerPlayer: Math.round(Number(count)), fileRoad: road }),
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
      <p className={styles.hint}>What players can do with files from a game client. The panel and plugins reach every file whatever these say.</p>

      <h4 className={styles.subgroup}>Player uploads</h4>

      <div className={styles.deliveries} role="radiogroup" aria-label="Player uploads">
        {[
          { id: true, label: "On", text: "Signed in players upload their own files." },
          { id: false, label: "Off", text: "Only the panel and plugins add files." },
        ].map((item) => (
          <button key={item.label} type="button" role="radio" aria-checked={item.id === uploads} onClick={() => setUploads(item.id)}>
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <h4 className={styles.subgroup}>Access of a new file</h4>

      <div className={styles.deliveries} role="radiogroup" aria-label="Access of a new file">
        {storageAccess.map((item) => (
          <button key={item.id} type="button" role="radio" aria-checked={item.id === access} onClick={() => setAccess(item.id)}>
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <h4 className={styles.subgroup}>Road of the bytes</h4>

      <div className={styles.deliveries} role="radiogroup" aria-label="Road of the bytes">
        {fileRoads.map((item) => (
          <button key={item.id} type="button" role="radio" aria-checked={item.id === road} onClick={() => setRoad(item.id)}>
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <p className={styles.hint}>
        Auto sends files the way storage connects: HTTP on HTTP, each file on a WebSocket of its own on WebSocket, on a stream of its own on WebTransport. Now files go on {roadNames[chosen]}. HTTP
        always stays open for them too, for signed links and the first file of a new client.
      </p>

      <h4 className={styles.subgroup}>Limits</h4>

      <div className={styles.fileLimits}>
        <label>
          <span>Biggest file in MB</span>
          <input type="number" min={0.001} max={5000} step="any" value={size} onChange={(event) => setSize(event.target.value)} />
        </label>

        <label>
          <span>Files of one player</span>
          <input type="number" min={1} max={10000} value={count} onChange={(event) => setCount(event.target.value)} />
        </label>
      </div>

      <p className={styles.hint}>The plan has the last word, a bigger size than it allows still stops at the plan.</p>

      <div className={styles.tokenSave}>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save files"}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "invalid" && <span className={styles.error}>A file is 0.001 to 5000 MB and a player has 1 to 10000 files.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </>
  );
}

// The settings of every module, and the tab that only Storage has
export function StorageSettings({ gameId, config, webSdk }: StorageSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      webSdk={webSdk}
      module="storage"
      config={config}
      extra={{
        label: "Files",
        panel: (onSaved) => <FileRules gameId={gameId} mode={config.mode} settings={config.settings} onSaved={onSaved} />,
      }}
    />
  );
}
