"use client";

import { useRef, useState, type MouseEvent } from "react";

import { deliveries, encryptions, keyExchanges, modes } from "@/lib/modules";

import styles from "../../game.module.css";
import type { RoomConnection } from "../room-state";

const tabs = [
  { id: "connection", label: "Connection" },
  { id: "security", label: "Security" },
] as const;

// A room hears its players all the time, HTTP can't bring its messages, and only rooms have WebTransport
const roomModes = [
  ...modes.filter((item) => item.id === "websocket"),
  { id: "webtransport", label: "WebTransport", text: "UDP in browsers too, the state of the room may arrive out of order." },
  ...modes.filter((item) => item.id === "tcp" || item.id === "udp"),
];

export const modeLabels: Record<RoomConnection["mode"], string> = { websocket: "WebSocket", webtransport: "WebTransport", tcp: "TCP", udp: "UDP" };

// The settings of how players reach the rooms of a template, they look like the settings of a module
export function ConnectionSettings({ gameId, templateId, connection, onSaved }: { gameId: string; templateId: string; connection: RoomConnection; onSaved: (connection: RoomConnection) => void }) {
  const [selected, setSelected] = useState(connection);
  const [tab, setTab] = useState<(typeof tabs)[number]["id"]>("connection");
  const [error, setError] = useState(false);
  const dialog = useRef<HTMLDialogElement>(null);
  const saving = useRef(Promise.resolve());
  const saved = useRef(connection);

  const overTls = selected.mode === "websocket" || selected.mode === "webtransport";

  // The choice shows at once, saves wait for each other so the last click always wins
  function save(change: Partial<RoomConnection>) {
    const next = { ...selected, ...change };

    setSelected(next);
    setError(false);

    saving.current = saving.current.then(async () => {
      try {
        const response = await fetch("/api/game/rooms/templates/save", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, templateId, connection: next }),
        });

        if (!response.ok) {
          throw new Error(`Saving failed with ${response.status}`);
        }

        saved.current = next;
        onSaved(next);
      } catch {
        setSelected(saved.current);
        setError(true);
      }
    });
  }

  // A click on the dialog itself landed on the backdrop, the content sits inside its own box
  function clickBackdrop(event: MouseEvent<HTMLDialogElement>) {
    if (event.target === dialog.current) {
      dialog.current.close();
    }
  }

  return (
    <>
      <button className={styles.gear} type="button" aria-label="Connection settings" title="Connection settings" onClick={() => dialog.current?.showModal()}>
        <svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M12.22 2h-.44a2 2 0 0 0-2 2v.18a2 2 0 0 1-1 1.73l-.43.25a2 2 0 0 1-2 0l-.15-.08a2 2 0 0 0-2.73.73l-.22.38a2 2 0 0 0 .73 2.73l.15.1a2 2 0 0 1 1 1.72v.51a2 2 0 0 1-1 1.74l-.15.09a2 2 0 0 0-.73 2.73l.22.38a2 2 0 0 0 2.73.73l.15-.08a2 2 0 0 1 2 0l.43.25a2 2 0 0 1 1 1.73V20a2 2 0 0 0 2 2h.44a2 2 0 0 0 2-2v-.18a2 2 0 0 1 1-1.73l.43-.25a2 2 0 0 1 2 0l.15.08a2 2 0 0 0 2.73-.73l.22-.39a2 2 0 0 0-.73-2.73l-.15-.08a2 2 0 0 1-1-1.74v-.5a2 2 0 0 1 1-1.74l.15-.09a2 2 0 0 0 .73-2.73l-.22-.38a2 2 0 0 0-2.73-.73l-.15.08a2 2 0 0 1-2 0l-.43-.25a2 2 0 0 1-1-1.73V4a2 2 0 0 0-2-2Z" />
          <circle cx="12" cy="12" r="3" />
        </svg>
      </button>

      <dialog ref={dialog} className={styles.modal} aria-label="Connection settings" onClick={clickBackdrop}>
        <div className={styles.modalBox}>
          <div className={styles.cardHead}>
            <h2>Connection</h2>
            <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
              ×
            </button>
          </div>

          <div className={styles.tabs} role="tablist" aria-label="Settings">
            {tabs.map((item) => (
              <button key={item.id} type="button" role="tab" aria-selected={item.id === tab} onClick={() => setTab(item.id)}>
                {item.label}
              </button>
            ))}
          </div>

          <div className={styles.tabPanel} role="tabpanel" aria-label="Connection" hidden={tab !== "connection"}>
            <h3 className={styles.group}>Connection</h3>
            <p className={styles.hint}>How the players of these rooms connect. A browser has no TCP or UDP and takes the WebSocket for them. WebTransport falls back to the WebSocket where UDP is blocked.</p>

            <div className={styles.choices} role="radiogroup" aria-label="Connection">
              {roomModes.map((item) => (
                <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.mode} onClick={() => item.id !== selected.mode && save({ mode: item.id as RoomConnection["mode"] })}>
                  <b>{item.label}</b>
                  <small>{item.text}</small>
                </button>
              ))}
            </div>

            <div className={`${styles.reveal} ${selected.mode === "udp" ? styles.revealOpen : ""}`}>
              <div>
                <h3 className={styles.group}>Delivery</h3>
                <p className={styles.hint}>What happens to a message when the network drops it.</p>

                <div className={styles.deliveries} role="radiogroup" aria-label="Delivery">
                  {deliveries.map((item) => (
                    <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.delivery} onClick={() => item.id !== selected.delivery && save({ delivery: item.id })}>
                      <b>{item.label}</b>
                      <small>{item.text}</small>
                    </button>
                  ))}
                </div>
              </div>
            </div>
          </div>

          <div className={styles.tabPanel} role="tabpanel" aria-label="Security" hidden={tab !== "security"}>
            <div className={`${styles.reveal} ${overTls ? styles.revealOpen : ""}`}>
              <div>
                <p className={styles.hint}>
                  {selected.mode === "webtransport"
                    ? "WebTransport is protected by the TLS of QUIC with the certificate of your HTTPS port."
                    : "The WebSocket is protected by TLS on the HTTPS port of your server, with a quantum safe key when the client supports it."}
                </p>
              </div>
            </div>

            <div className={`${styles.reveal} ${overTls ? "" : styles.revealOpen}`}>
              <div>
                <p className={styles.hint}>New sessions use these settings, players in open rooms keep theirs.</p>

                <h4 className={styles.subgroup}>Encryption</h4>
                <div className={styles.choices} role="radiogroup" aria-label="Encryption">
                  {encryptions.map((item) => (
                    <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.encryption} onClick={() => item.id !== selected.encryption && save({ encryption: item.id })}>
                      <b>{item.label}</b>
                      <small>{item.text}</small>
                    </button>
                  ))}
                </div>

                <h4 className={styles.subgroup}>Key exchange</h4>
                <div className={styles.deliveries} role="radiogroup" aria-label="Key exchange">
                  {keyExchanges.map((item) => (
                    <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.keyExchange} onClick={() => item.id !== selected.keyExchange && save({ keyExchange: item.id })}>
                      <b>{item.label}</b>
                      <small>{item.text}</small>
                    </button>
                  ))}
                </div>
              </div>
            </div>
          </div>

          {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
        </div>
      </dialog>
    </>
  );
}
