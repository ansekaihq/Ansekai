"use client";

import { useEffect, useRef } from "react";

import styles from "../game.module.css";
import own from "./mail-accounts.module.css";
import type { Tester } from "./ready";

// Who gets the test, asked only when there is more than one to pick from
export function PickTester({ testers, onPick, onClose }: { testers: Tester[]; onPick: (address: string) => void; onClose: () => void }) {
  const dialog = useRef<HTMLDialogElement>(null);

  useEffect(() => {
    dialog.current?.showModal();
  }, []);

  return (
    <dialog ref={dialog} className={`${styles.modal} ${own.pick}`} aria-label="Send a test to" onClick={(event) => event.target === dialog.current && dialog.current.close()} onClose={onClose}>
      <div className={styles.modalBox}>
        <div className={styles.cardHead}>
          <h2>Send a test to</h2>
          <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
            ×
          </button>
        </div>
        <ul className={own.readers}>
          {testers.map((tester) => (
            <li key={tester.address}>
              <button
                type="button"
                disabled={tester.left === 0}
                onClick={() => {
                  onPick(tester.address);
                  dialog.current?.close();
                }}
              >
                <b>{tester.own ? "You" : tester.address}</b>
                <small>{tester.left === 0 ? "Got five in the last 24 hours" : tester.own ? tester.address : `${tester.left} left today`}</small>
              </button>
            </li>
          ))}
        </ul>
      </div>
    </dialog>
  );
}
