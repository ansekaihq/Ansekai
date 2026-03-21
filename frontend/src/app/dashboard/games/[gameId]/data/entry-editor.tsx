"use client";

import { useEffect, useRef, useState } from "react";

import styles from "../game.module.css";
import type { Entry } from "./data-browser";

export type Editing = { entry: Entry | null }; // No entry means a new key

type EntryEditorProps = {
  gameId: string;
  playerId: string;
  editing: Editing;
  onClose: () => void;
  onChanged: () => void;
};

type Problem = "json" | "key" | "conflict" | "failed" | null;

const problems: Record<Exclude<Problem, null>, string> = {
  json: "This isn't valid JSON.",
  key: "Keys use letters, digits and _ - . : only.",
  conflict: "The game changed this key, or the key already exists. Close this and open it again.",
  failed: "Couldn't do that. Try again.",
};

export function EntryEditor({ gameId, playerId, editing, onClose, onChanged }: EntryEditorProps) {
  const modal = useRef<HTMLDialogElement>(null);
  const entry = editing.entry;
  const [key, setKey] = useState(entry?.key ?? "");
  const [text, setText] = useState(entry ? JSON.stringify(entry.value, null, 2) : "");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<Problem>(null);
  const [sure, setSure] = useState(false); // Saved progress can't come back, so a delete takes two clicks

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  async function send(path: string, body: object) {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch(`/api/game/data/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, playerId, ...body }),
      });

      if (response.ok) {
        onChanged();
        modal.current?.close();
      } else {
        setProblem(response.status === 409 ? "conflict" : response.status === 400 ? "key" : "failed");
      }
    } catch {
      setProblem("failed");
    }

    setPending(false);
  }

  function save() {
    let value: unknown;

    try {
      value = JSON.parse(text);
    } catch {
      setProblem("json");
      return;
    }

    // The version stops the panel from silently writing over a save of the game
    void send("set", { key: key.trim(), value, version: entry?.version ?? 0 });
  }

  return (
    <dialog ref={modal} className={styles.smallModal} aria-label={entry ? entry.key : "New key"} onClose={onClose}>
      <h3>{entry ? entry.key : "New key"}</h3>

      {entry ? <p className={styles.hint}>Version {entry.version}. The panel can change this whatever its access says.</p> : <input aria-label="Key" placeholder="gold" maxLength={128} spellCheck={false} value={key} onChange={(event) => setKey(event.target.value)} />}

      <textarea aria-label="Value as JSON" placeholder='{"level": 1}' spellCheck={false} value={text} onChange={(event) => setText(event.target.value)} />

      {problem && <p className={styles.error}>{problems[problem]}</p>}

      <div className={styles.modalActions}>
        {entry && (
          <button className={`${styles.dangerButton} ${styles.pushLeft}`} type="button" disabled={pending} onClick={() => (sure ? void send("delete", { key: entry.key }) : setSure(true))}>
            {sure ? "Delete for good" : "Delete"}
          </button>
        )}

        <button className={styles.quietButton} type="button" disabled={pending} onClick={() => modal.current?.close()}>
          Cancel
        </button>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save"}
        </button>
      </div>
    </dialog>
  );
}
