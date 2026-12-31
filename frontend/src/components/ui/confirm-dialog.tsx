"use client";

import { useEffect, useId, useRef } from "react";

import styles from "./confirm-dialog.module.css";

type ConfirmDialogProps = {
  title: string;
  subject?: string; // What goes, shown on its own line
  text: string;
  points?: string[]; // What happens then, one line each above the text
  calm?: boolean; // It can be taken back any time, its button isn't red
  action: string;
  pending?: boolean;
  cancel?: string;
  waiting?: string;
  onConfirm: () => void;
  onClose: () => void;
};

// Asks before something that can't be undone or that others feel, it opens when it shows up and the parent drops it when it closes
// Cancel gets the focus, so Enter never deletes by accident
export function ConfirmDialog({ title, subject, text, points = [], calm = false, action, pending = false, cancel = "Cancel", waiting = "One moment...", onConfirm, onClose }: ConfirmDialogProps) {
  const modal = useRef<HTMLDialogElement>(null);
  const titleId = useId();

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  return (
    <dialog ref={modal} className={styles.modal} aria-labelledby={titleId} onClose={onClose}>
      <h3 id={titleId}>{title}</h3>
      {subject && <p className={styles.subject}>{subject}</p>}
      {points.length > 0 && (
        <ul className={styles.points}>
          {points.map((point) => (
            <li key={point}>{point}</li>
          ))}
        </ul>
      )}
      <p className={styles.text}>{text}</p>

      <div className={styles.actions}>
        <button className={styles.cancel} type="button" disabled={pending} autoFocus onClick={() => modal.current?.close()}>
          {cancel}
        </button>
        <button className={calm ? styles.calm : styles.danger} type="button" disabled={pending} onClick={onConfirm}>
          {pending ? waiting : action}
        </button>
      </div>
    </dialog>
  );
}
