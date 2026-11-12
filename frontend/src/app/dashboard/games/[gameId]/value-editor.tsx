"use client";

import { useEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";

import styles from "./game.module.css";

export type Editing = { name: string; value: unknown; version: number } | { start: string }; // Only a start means a new one

type ValueEditorProps = {
  endpoint: string;
  target: object; // Says whose value this is
  field: "key" | "path"; // The name of the value in the request
  placeholder: string;
  editing: Editing;
  onClose: () => void;
  onChanged: () => void;
};

type Problem = "json" | "name" | "conflict" | "full" | "failed" | null;

const problems: Record<Exclude<Problem, null>, string> = {
  json: "This isn't valid JSON.",
  name: "Names use letters, digits and _ - . : only.",
  conflict: "The game changed this, or it already exists. Close this and open it again.",
  full: "Your plan has no room left for this. Free some space or move to a bigger plan.",
  failed: "Couldn't do that. Try again.",
};

export function ValueEditor({ endpoint, target, field, placeholder, editing, onClose, onChanged }: ValueEditorProps) {
  const modal = useRef<HTMLDialogElement>(null);
  const entry = "name" in editing ? editing : null;
  const [name, setName] = useState(entry?.name ?? ("start" in editing ? editing.start : ""));
  const [text, setText] = useState(entry ? JSON.stringify(entry.value, null, 2) : "");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<Problem>(null);
  const [asking, setAsking] = useState(false); // Saved progress can't come back, so a delete asks first

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  async function send(path: string, body: object) {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch(`${endpoint}/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ ...target, ...body }),
      });

      if (response.ok) {
        onChanged();
        modal.current?.close();
      } else {
        const answer = (await response.json().catch(() => null)) as { error?: string } | null;

        setProblem(answer?.error === "storage_full" ? "full" : response.status === 409 ? "conflict" : response.status === 400 ? "name" : "failed");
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
    void send("set", { [field]: name.trim(), value, version: entry?.version ?? 0 });
  }

  return (
    <dialog ref={modal} className={styles.smallModal} aria-label={entry ? entry.name : "New value"} onClose={onClose}>
      <h3>{entry ? entry.name : "New value"}</h3>

      {entry ? <p className={styles.hint}>Version {entry.version}. The panel can change this whatever its access says.</p> : <input aria-label="Name" placeholder={placeholder} maxLength={256} spellCheck={false} value={name} onChange={(event) => setName(event.target.value)} />}

      <textarea aria-label="Value as JSON" placeholder='{"level": 1}' spellCheck={false} value={text} onChange={(event) => setText(event.target.value)} />

      {problem && <p className={styles.error}>{problems[problem]}</p>}

      <div className={styles.modalActions}>
        {entry && (
          <button className={`${styles.dangerButton} ${styles.pushLeft}`} type="button" disabled={pending} onClick={() => setAsking(true)}>
            Delete
          </button>
        )}

        <button className={styles.quietButton} type="button" disabled={pending} onClick={() => modal.current?.close()}>
          Cancel
        </button>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : "Save"}
        </button>
      </div>

      {entry && asking && (
        <ConfirmDialog
          title="Delete this value?"
          subject={entry.name}
          text="The game loses it at once, a deleted value can't come back."
          action="Delete"
          onClose={() => setAsking(false)}
          onConfirm={() => {
            setAsking(false);
            void send("delete", { [field]: entry.name });
          }}
        />
      )}
    </dialog>
  );
}
