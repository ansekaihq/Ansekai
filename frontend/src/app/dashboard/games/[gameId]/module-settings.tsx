"use client";

import { useRouter } from "next/navigation";
import { useRef, useState, type MouseEvent } from "react";

import type { ModuleConfig } from "@/lib/auth";
import { deliveries, encryptions, gameModules, modes } from "@/lib/modules";

import styles from "./game.module.css";

type ModuleSettingsProps = {
  gameId: string;
  module: string;
  config: ModuleConfig;
};

// The gear next to the name of a module opens its settings
export function ModuleSettings({ gameId, module, config }: ModuleSettingsProps) {
  const router = useRouter();
  const [selected, setSelected] = useState(config);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState(false);
  const dialog = useRef<HTMLDialogElement>(null);

  const allowed = gameModules.find((item) => item.id === module)?.deliveries ?? [];

  async function save(change: Partial<ModuleConfig>) {
    const previous = selected;
    const next = { ...selected, ...change };

    setSelected(next);
    setPending(true);
    setError(false);

    try {
      const response = await fetch("/api/game/module", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, module, ...next }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }

      router.refresh();
    } catch {
      setSelected(previous);
      setError(true);
    }

    setPending(false);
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

      <dialog ref={dialog} className={styles.modal} aria-label="Settings" onClick={clickBackdrop}>
        <div className={styles.modalBox}>
          <div className={styles.cardHead}>
            <h2>Settings</h2>
            <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
              ×
            </button>
          </div>

          <h3 className={styles.group}>Connection</h3>
          <p className={styles.hint}>How game clients reach this module. The other connections stay closed for it.</p>

          <div className={styles.choices} role="radiogroup" aria-label="Connection">
            {modes.map((item) => (
              <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.mode} disabled={pending} onClick={() => item.id !== selected.mode && save({ mode: item.id })}>
                <b>{item.label}</b>
                <small>{item.text}</small>
              </button>
            ))}
          </div>

          {selected.mode === "udp" && (
            <>
              <h3 className={styles.group}>Delivery</h3>
              <p className={styles.hint}>What happens to a message when the network drops it.</p>

              <div className={styles.deliveries} role="radiogroup" aria-label="Delivery">
                {deliveries.map((item) => {
                  const open = allowed.includes(item.id);

                  return (
                    <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.delivery} disabled={!open || pending} onClick={() => item.id !== selected.delivery && save({ delivery: item.id })}>
                      <b>{item.label}</b>
                      <small>{open ? item.text : "Not available for this module."}</small>
                    </button>
                  );
                })}
              </div>
            </>
          )}

          <h3 className={styles.group}>Security</h3>

          {selected.mode === "http" ? (
            <p className={styles.hint}>HTTP is protected by TLS on the HTTPS port of your server.</p>
          ) : (
            <>
              <p className={styles.hint}>How messages are encrypted. New sessions use this method.</p>

              <div className={styles.deliveries} role="radiogroup" aria-label="Encryption">
                {encryptions.map((item) => (
                  <button key={item.id} type="button" role="radio" aria-checked={item.id === selected.encryption} disabled={pending} onClick={() => item.id !== selected.encryption && save({ encryption: item.id })}>
                    <b>{item.label}</b>
                    <small>{item.text}</small>
                  </button>
                ))}
              </div>
            </>
          )}

          {error && <p className={styles.error}>Couldn&apos;t save that. Try again.</p>}
        </div>
      </dialog>
    </>
  );
}
