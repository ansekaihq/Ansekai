"use client";

import { useRouter } from "next/navigation";
import { useRef, useState, type FormEvent } from "react";

import styles from "./game.module.css";

const errors: Record<string, string> = {
  name_mismatch: "The name doesn't match the name of the game.",
  game_not_found: "This game is already deleted.",
};

// A game goes only when its name is typed again, its clients stop at once and what it kept goes after 60 days
export function DeleteGame({ gameId, name }: { gameId: string; name: string }) {
  const router = useRouter();
  const modal = useRef<HTMLDialogElement>(null);
  const [typed, setTyped] = useState("");
  const [pending, setPending] = useState(false);
  const [error, setError] = useState<string | null>(null);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/game/delete", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, name: typed }),
      });

      if (response.ok) {
        router.push("/dashboard");
        router.refresh();
        return;
      }

      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      setError((body?.error && errors[body.error]) || "Couldn't delete the game. Try again.");
    } catch {
      setError("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  return (
    <section className={styles.dangerZone}>
      <div>
        <h2>Delete this game</h2>
        <p>Its players can&apos;t sign in and its loops stop at once. Its players, saves and files are deleted after 60 days, its usage stays on your bill.</p>
      </div>

      <button
        className={styles.dangerButton}
        type="button"
        onClick={() => {
          setTyped("");
          setError(null);
          modal.current?.showModal();
        }}
      >
        Delete game
      </button>

      <dialog ref={modal} className={styles.smallModal} aria-labelledby="delete-title">
        <form onSubmit={submit}>
          <h3 id="delete-title">Delete {name}?</h3>
          <p className={styles.deleteNote}>
            Type <b>{name}</b> to confirm.
          </p>
          <input value={typed} autoFocus aria-label="Name of the game" onChange={(event) => setTyped(event.target.value)} />

          {error && (
            <p className={styles.deleteError} role="alert">
              {error}
            </p>
          )}

          <div className={styles.modalActions}>
            <button className={styles.quietButton} type="button" onClick={() => modal.current?.close()}>
              Cancel
            </button>
            <button className={styles.dangerButton} type="submit" disabled={pending || typed !== name}>
              {pending ? "Deleting..." : "Delete game"}
            </button>
          </div>
        </form>
      </dialog>
    </section>
  );
}
