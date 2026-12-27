"use client";

import { useEffect, useLayoutEffect, useRef, useState } from "react";

import styles from "../../game.module.css";
import type { Player } from "./user-list";

export type UserMenu = {
  player: Player;
  x: number;
  y: number;
};

type UserActionsProps = {
  gameId: string;
  menu: UserMenu | null;
  onClose: () => void;
  onChanged: () => void;
};

type Dialog = { kind: "delete" | "sessions" | "password" | "email"; player: Player };

const edgeGap = 8;
const passwordBytes = 12;

// Readable by a person, strong enough to hand over once
function newPassword() {
  const bytes = crypto.getRandomValues(new Uint8Array(passwordBytes));

  return btoa(String.fromCharCode(...bytes)).replaceAll("+", "-").replaceAll("/", "_");
}

async function post(path: string, body: object) {
  const response = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });

  if (!response.ok) {
    throw new Error((await response.json().catch(() => null))?.error ?? "failed");
  }
}

// The menu of a row and the questions that come before a change
export function UserActions({ gameId, menu, onClose, onChanged }: UserActionsProps) {
  const list = useRef<HTMLDivElement>(null);
  const modal = useRef<HTMLDialogElement>(null);
  const [dialog, setDialog] = useState<Dialog | null>(null);
  const [password, setPassword] = useState("");
  const [email, setEmail] = useState("");
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");
  const [notice, setNotice] = useState("");

  // A menu near the edge of the screen opens toward the inside
  useLayoutEffect(() => {
    const node = list.current;

    if (!node || !menu) {
      return;
    }

    const box = node.getBoundingClientRect();

    node.style.left = `${Math.max(edgeGap, Math.min(menu.x, window.innerWidth - box.width - edgeGap))}px`;
    node.style.top = `${Math.max(edgeGap, Math.min(menu.y, window.innerHeight - box.height - edgeGap))}px`;
    node.querySelector("button")?.focus({ preventScroll: true });
  }, [menu]);

  useEffect(() => {
    if (!menu) {
      return;
    }

    const close = (event: Event) => {
      if (!(event.target instanceof Node) || !list.current?.contains(event.target)) {
        onClose();
      }
    };

    const key = (event: KeyboardEvent) => {
      if (event.key === "Escape") {
        onClose();
      }
    };

    window.addEventListener("pointerdown", close);
    window.addEventListener("scroll", close, true);
    window.addEventListener("resize", onClose);
    window.addEventListener("keydown", key);

    return () => {
      window.removeEventListener("pointerdown", close);
      window.removeEventListener("scroll", close, true);
      window.removeEventListener("resize", onClose);
      window.removeEventListener("keydown", key);
    };
  }, [menu, onClose]);

  useEffect(() => {
    if (dialog) {
      modal.current?.showModal();
    }
  }, [dialog]);

  function ask(kind: Dialog["kind"]) {
    if (!menu) {
      return;
    }

    setDialog({ kind, player: menu.player });
    setPassword(kind === "password" ? newPassword() : "");
    setEmail("");
    setError("");
    setNotice("");
    onClose();
  }

  async function copyId() {
    if (!menu) {
      return;
    }

    const { id } = menu.player;

    onClose();

    try {
      await navigator.clipboard.writeText(id);
      setNotice("User id copied.");
    } catch {
      setNotice(`User id: ${id}`);
    }
  }

  async function confirm() {
    if (!dialog) {
      return;
    }

    const target = { gameId, playerId: dialog.player.id };

    setPending(true);
    setError("");

    try {
      if (dialog.kind === "delete") {
        await post("/api/game/player/delete", target);
        setNotice(`${dialog.player.email} was deleted.`);
      } else if (dialog.kind === "sessions") {
        await post("/api/game/player/reset-sessions", target);
        setNotice(`${dialog.player.email} was signed out everywhere.`);
      } else if (dialog.kind === "email") {
        await post("/api/game/player/email", { ...target, email });
        setNotice(`${dialog.player.email} signs in with ${email.trim()} now.`);
      } else {
        await post("/api/game/player/reset-password", { ...target, password });
        setNotice(`Password of ${dialog.player.email} was changed.`);
      }

      modal.current?.close();
      onChanged();
    } catch (problem) {
      const words: Record<string, string> = { email_taken: "Another player of this game has that email.", invalid_email: "That is no email address." };

      setError(words[(problem as Error).message] ?? "Couldn't do that. Try again.");
    }

    setPending(false);
  }

  const copy = {
    delete: { title: "Delete this user?", text: "The account and its sessions are gone for good.", action: "Delete" },
    sessions: { title: "Reset sessions?", text: "The player is signed out on every device.", action: "Reset sessions" },
    password: { title: "Reset password", text: "Give this password to the player now, it won't be shown again. Their sessions close too.", action: "Reset password" },
    email: { title: "Change the email", text: "For a player who lost the mailbox. Make sure it is the owner of the account who asks: whoever has the new mailbox gets in. The sessions close.", action: "Change email" },
  }[dialog?.kind ?? "delete"];

  return (
    <>
      {notice && (
        <p className={styles.notice} role="status">
          {notice}
        </p>
      )}

      {menu && (
        <div ref={list} className={styles.rowActions} role="menu" aria-label={`Actions for ${menu.player.email}`} style={{ left: menu.x, top: menu.y }}>
          <button type="button" role="menuitem" onClick={copyId}>
            Copy User ID
          </button>
          {/* A guest has no email, a password alone would be of no use */}
          {!menu.player.guest && (
            <button type="button" role="menuitem" onClick={() => ask("password")}>
              Reset Password
            </button>
          )}
          {!menu.player.guest && (
            <button type="button" role="menuitem" onClick={() => ask("email")}>
              Change Email
            </button>
          )}
          <button type="button" role="menuitem" onClick={() => ask("sessions")}>
            Reset Sessions
          </button>
          <hr />
          <button className={styles.danger} type="button" role="menuitem" onClick={() => ask("delete")}>
            Delete This User
          </button>
        </div>
      )}

      <dialog ref={modal} className={styles.smallModal} aria-label={copy.title} onClose={() => setDialog(null)}>
        <h3>{copy.title}</h3>
        <p className={styles.hint}>{dialog?.player.email}</p>
        <p className={styles.hint}>{copy.text}</p>

        {dialog?.kind === "password" && <input aria-label="New password" value={password} minLength={8} maxLength={128} spellCheck={false} onChange={(event) => setPassword(event.target.value)} />}

        {dialog?.kind === "email" && <input type="email" aria-label="New email" placeholder="player@example.com" value={email} maxLength={254} spellCheck={false} onChange={(event) => setEmail(event.target.value)} />}

        {error && <p className={styles.error}>{error}</p>}

        <div className={styles.modalActions}>
          <button className={styles.quietButton} type="button" disabled={pending} onClick={() => modal.current?.close()}>
            Cancel
          </button>
          <button className={styles.dangerButton} type="button" disabled={pending} onClick={confirm}>
            {pending ? "One moment..." : copy.action}
          </button>
        </div>
      </dialog>
    </>
  );
}
