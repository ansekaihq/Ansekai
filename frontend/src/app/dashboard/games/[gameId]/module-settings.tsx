"use client";

import { useRouter } from "next/navigation";
import { useRef, useState, type MouseEvent, type ReactNode } from "react";

import type { ModuleConfig } from "@/lib/auth";
import { browserModes, deliveries, encryptions, gameModules, keyExchanges, modes } from "@/lib/modules";

import styles from "./game.module.css";
import { ExclusiveSwitch } from "./exclusive-switch";
import { ModuleLimitsEditor } from "./module-limits";

type ModuleSettingsProps = {
  gameId: string;
  module: string;
  config: ModuleConfig;
  webSdk: boolean; // The Web SDK keeps HTTP open next to an only connection
  extra?: { label: string; panel: (onSaved: () => void) => ReactNode }; // A tab that only this module has
};

const tabs = [
  { id: "connection", label: "Connection" },
  { id: "security", label: "Security" },
  { id: "rate", label: "Rate limit" },
  { id: "access", label: "Access" },
] as const;

type Tab = (typeof tabs)[number]["id"] | "extra";

// The gear next to the name of a module opens its settings
export function ModuleSettings({ gameId, module, config, webSdk, extra }: ModuleSettingsProps) {
  const router = useRouter();
  const [selected, setSelected] = useState(config);
  const [error, setError] = useState(false);
  const [tab, setTab] = useState<Tab>("connection");
  const dialog = useRef<HTMLDialogElement>(null);
  const saving = useRef(Promise.resolve());
  const saved = useRef(config);
  const [changed, setChanged] = useState(false);

  const allowed = gameModules.find((item) => item.id === module)?.deliveries ?? [];
  const overTls = selected.mode === "http" || selected.mode === "websocket" || selected.mode === "webtransport";
  const overLink = selected.mode === "tcp" || selected.mode === "udp";
  const streams = gameModules.find((item) => item.id === module)?.streams ?? false;
  const httpOnly = gameModules.find((item) => item.id === module)?.httpOnly ?? false; // One request at start, cached by HTTP
  const browser = selected.browser ?? ["webtransport", "websocket"];

  // One of them stays on, with both a browser tries WebTransport first
  function toggleBrowser(mode: (typeof browser)[number]) {
    const next = browser.includes(mode) ? browser.filter((item) => item !== mode) : [...browser, mode];

    if (next.length > 0) {
      save({ browser: browserModes.map((item) => item.id).filter((id) => next.includes(id)) });
    }
  }

  // The choice shows at once, saves wait for each other so the last click always wins
  function save(change: Partial<ModuleConfig>) {
    const next = { ...selected, ...change };

    setSelected(next);
    setError(false);

    saving.current = saving.current.then(async () => {
      try {
        const response = await fetch("/api/game/module", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, module, mode: next.mode, delivery: next.delivery, encryption: next.encryption, keyExchange: next.keyExchange, sdkAccess: next.sdkAccess, browser: next.browser }),
        });

        if (!response.ok) {
          throw new Error(`Saving failed with ${response.status}`);
        }

        saved.current = next;
        setChanged(true);
      } catch {
        setSelected(saved.current);
        setError(true);
      }
    });
  }

  // The page behind the modal only catches up when the modal is gone, so nothing moves under it
  function closed() {
    if (changed) {
      setChanged(false);
      router.refresh();
    }
  }

  // A click on the dialog itself landed on the backdrop, the content sits inside its own box
  function clickBackdrop(event: MouseEvent<HTMLDialogElement>) {
    if (event.target === dialog.current) {
      dialog.current.close();
    }
  }

  return (
    <>
      <button className={styles.gear} type="button" aria-label="Settings" title="Settings" onClick={() => dialog.current?.showModal()}>
        <svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M12.22 2h-.44a2 2 0 0 0-2 2v.18a2 2 0 0 1-1 1.73l-.43.25a2 2 0 0 1-2 0l-.15-.08a2 2 0 0 0-2.73.73l-.22.38a2 2 0 0 0 .73 2.73l.15.1a2 2 0 0 1 1 1.72v.51a2 2 0 0 1-1 1.74l-.15.09a2 2 0 0 0-.73 2.73l.22.38a2 2 0 0 0 2.73.73l.15-.08a2 2 0 0 1 2 0l.43.25a2 2 0 0 1 1 1.73V20a2 2 0 0 0 2 2h.44a2 2 0 0 0 2-2v-.18a2 2 0 0 1 1-1.73l.43-.25a2 2 0 0 1 2 0l.15.08a2 2 0 0 0 2.73-.73l.22-.39a2 2 0 0 0-.73-2.73l-.15-.08a2 2 0 0 1-1-1.74v-.5a2 2 0 0 1 1-1.74l.15-.09a2 2 0 0 0 .73-2.73l-.22-.38a2 2 0 0 0-2.73-.73l-.15.08a2 2 0 0 1-2 0l-.43-.25a2 2 0 0 1-1-1.73V4a2 2 0 0 0-2-2Z" />
          <circle cx="12" cy="12" r="3" />
        </svg>
      </button>

      <dialog ref={dialog} className={styles.modal} aria-label="Settings" onClick={clickBackdrop} onClose={closed}>
        <div className={styles.modalBox}>
          <div className={styles.cardHead}>
            <h2>Settings</h2>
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

            {extra && (
              <button type="button" role="tab" aria-selected={tab === "extra"} onClick={() => setTab("extra")}>
                {extra.label}
              </button>
            )}
          </div>

          <div className={styles.tabPanel} role="tabpanel" aria-label="Connection" hidden={tab !== "connection"}>
            <div className={styles.row}>
              <span>
                <b>SDK access</b>
                <small>{selected.sdkAccess ? "Game clients can call this module." : "Game clients are refused, only the panel and server side code reach it."}</small>
              </span>

              <button className={styles.toggle} type="button" role="switch" aria-checked={selected.sdkAccess} aria-label="SDK access" onClick={() => save({ sdkAccess: !selected.sdkAccess })}>
                <i />
              </button>
            </div>

            {httpOnly ? (
              <>
                <h3 className={styles.group}>Connection</h3>
                <p className={styles.hint}>
                  This module always answers over HTTPS. A game asks once at its start, and the answer carries an etag: when nothing changed the server says so with 304 and sends
                  nothing more, the device keeps the version it has. That cache lives in HTTP itself, and a socket held open for one answer would only cost a connection.
                </p>
              </>
            ) : (
              <>
            <h3 className={styles.group}>Connection</h3>
            <p className={styles.hint}>Where this module wants its clients.</p>

            <div className={`${styles.choices} ${styles.modeChoices}`} role="radiogroup" aria-label="Connection">
              {modes.filter((item) => !streams || (item.id !== "tcp" && item.id !== "udp")).map((item) => (
                <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.mode} onClick={() => item.id !== selected.mode && save({ mode: item.id })}>
                  <b>{item.label}</b>
                  <small>{item.text}</small>
                </button>
              ))}
          </div>

          <ExclusiveSwitch gameId={gameId} module={module} config={selected} webSdk={webSdk} onSaved={(change) => {
            setSelected((current) => ({ ...current, ...change }));
            saved.current = { ...saved.current, ...change };
            setChanged(true);
          }} />

          <div className={`${styles.reveal} ${overLink ? styles.revealOpen : ""}`}>
            <div>
              <h3 className={styles.group}>Browsers</h3>
              <p className={styles.hint}>A browser can&apos;t open {selected.mode === "udp" ? "UDP" : "TCP"}, the Web SDK takes these instead. With both on it tries WebTransport first and takes the WebSocket where UDP is blocked.</p>

              <div className={`${styles.choices} ${styles.fourChoices}`} role="group" aria-label="Browsers">
                {browserModes.map((item) => {
                  const on = browser.includes(item.id);

                  return (
                    <button key={item.id} type="button" role="checkbox" aria-checked={on} disabled={on && browser.length === 1} onClick={() => toggleBrowser(item.id)}>
                      <b>{item.label}</b>
                      <small>{on && browser.length === 1 ? "The only one on, a browser needs one of them." : item.text}</small>
                    </button>
                  );
                })}
              </div>
            </div>
          </div>

          <div className={`${styles.reveal} ${selected.mode === "udp" ? styles.revealOpen : ""}`}>
            <div>
              <h3 className={styles.group}>Delivery</h3>
              <p className={styles.hint}>What happens to a message when the network drops it.</p>

              <div className={styles.deliveries} role="radiogroup" aria-label="Delivery">
                {deliveries.map((item) => {
                  const open = allowed.includes(item.id);

                  return (
                    <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.delivery} disabled={!open} onClick={() => item.id !== selected.delivery && save({ delivery: item.id })}>
                      <b>{item.label}</b>
                      <small>{open ? item.text : "Not available for this module."}</small>
                    </button>
                  );
                })}
              </div>
            </div>
          </div>
              </>
            )}

          </div>

          <div className={styles.tabPanel} role="tabpanel" aria-label="Security" hidden={tab !== "security"}>
            <div className={`${styles.reveal} ${overTls ? styles.revealOpen : ""}`}>
              <div>
                <p className={styles.hint}>{selected.mode === "webtransport"
                    ? "WebTransport is protected by the TLS of QUIC with the certificate of your HTTPS port."
                    : `${selected.mode === "http" ? "HTTP" : "WebSocket"} is protected by TLS on the HTTPS port of your server, with a quantum safe key when the client supports it.`}</p>
              </div>
          </div>

          <div className={`${styles.reveal} ${overTls ? "" : styles.revealOpen}`}>
            <div>
              <p className={styles.hint}>New sessions use these settings.</p>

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

          {extra && (
            <div className={styles.tabPanel} role="tabpanel" aria-label={extra.label} hidden={tab !== "extra"}>
              {extra.panel(() => setChanged(true))}
            </div>
          )}

          <ModuleLimitsEditor gameId={gameId} module={module} limits={config.limits} view={tab === "rate" || tab === "access" ? tab : null} onSaved={() => setChanged(true)} />

          {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
        </div>
      </dialog>
    </>
  );
}
