"use client";

import Link from "next/link";
import { useEffect, useId, useRef } from "react";

import { dictionaries, type Language } from "@/lib/i18n";

import styles from "./gate.module.css";

// The codes of a critical change go to the email of the admin, without one it can only be added first
export function EmailFirst({ adminPath, language, onDone }: { adminPath: string; language: Language; onDone: () => void }) {
  const text = dictionaries[language].admin.gate;
  const modal = useRef<HTMLDialogElement>(null);
  const id = useId();

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  return (
    <dialog ref={modal} className={styles.dialog} aria-labelledby={id} onClose={onDone}>
      <div className={styles.form}>
        <h2 id={id}>{text.emailTitle}</h2>
        <p className={styles.soft}>{text.emailText}</p>
        <div className={styles.end}>
          <button className={styles.quiet} type="button" onClick={() => modal.current?.close()}>
            {text.cancel}
          </button>
          <Link className={styles.dark} href={`/${adminPath}/setup`} onClick={() => modal.current?.close()}>
            {text.emailOpen}
          </Link>
        </div>
      </div>
    </dialog>
  );
}
