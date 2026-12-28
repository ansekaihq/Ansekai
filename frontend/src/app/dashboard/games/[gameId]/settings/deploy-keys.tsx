"use client";

import { useCallback, useEffect, useRef, useState, type FormEvent } from "react";

import { Empty } from "@/components/ui/empty";

import styles from "../game.module.css";

type Scope = "read" | "write" | "publish" | "delete";
type DeployKey = { id: string; name: string; prefix: string; scopes: Scope[]; createdAt: string; lastUsedAt: string | null };

const scopes: { id: Scope; label: string; title: string }[] = [
  { id: "read", label: "Read", title: "List and read plugins, room templates and loops" },
  { id: "write", label: "Write", title: "Make and save them, the live version stays" },
  { id: "publish", label: "Publish", title: "Put a version live or back" },
  { id: "delete", label: "Delete", title: "Delete plugins, room templates and loops" },
];

const problems: Record<string, string> = {
  invalid_name: "Give the key a name of up to 60 characters.",
  invalid_scopes: "Pick at least one scope.",
  too_many_keys: "A game has 20 keys at most, delete one you don't use.",
  key_not_found: "That key is already deleted.",
};

function when(date: string | null) {
  return date ? new Date(date).toLocaleDateString("en-US", { dateStyle: "medium", timeZone: "UTC" }) : "Never";
}

async function send(path: string, body: object) {
  const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
  const answer = (await response.json().catch(() => null)) as { error?: string; key?: DeployKey; secret?: string } | null;

  if (!response.ok) {
    throw new Error(answer?.error ?? "");
  }

  return answer ?? {};
}

// Keys for tools like the CLI: each one reaches the code of this game only, with the scopes picked here, and shows once
export function DeployKeys({ gameId }: { gameId: string }) {
  const [keys, setKeys] = useState<DeployKey[] | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [name, setName] = useState("");
  const [picked, setPicked] = useState<Scope[]>(["read", "write"]);
  const [secret, setSecret] = useState<string | null>(null);
  const [copied, setCopied] = useState(false);
  const [pending, setPending] = useState(false);
  const [leaving, setLeaving] = useState<DeployKey | null>(null);
  const [open, setOpen] = useState<"new" | "delete" | null>(null); // A problem shows in the window it came from
  const making = useRef<HTMLDialogElement>(null);
  const deleting = useRef<HTMLDialogElement>(null);

  const load = useCallback(async () => {
    const response = await fetch(`/api/deploy-keys?${new URLSearchParams({ gameId })}`);

    if (!response.ok) {
      setProblem("Couldn't load the keys. Try again.");
      return;
    }

    setKeys(((await response.json()) as { keys: DeployKey[] }).keys);
  }, [gameId]);

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  function fail(error: unknown) {
    setProblem(problems[(error as Error).message] ?? "Couldn't do that. Try again.");
  }

  async function create(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const answer = await send("/api/deploy-keys/create", { gameId, name, scopes: picked });

      setKeys((known) => [...(known ?? []), answer.key as DeployKey]);
      setSecret(answer.secret ?? null);
      setCopied(false);
    } catch (error) {
      fail(error);
    }

    setPending(false);
  }

  // A scope changes at once, the key in a tool doesn't change
  async function toggle(key: DeployKey, scope: Scope) {
    const next = key.scopes.includes(scope) ? key.scopes.filter((item) => item !== scope) : [...key.scopes, scope];

    if (next.length === 0) {
      return;
    }

    setProblem(null);

    try {
      const answer = await send("/api/deploy-keys/scopes", { gameId, keyId: key.id, scopes: next });

      setKeys((known) => (known ?? []).map((item) => (item.id === key.id ? (answer.key as DeployKey) : item)));
    } catch (error) {
      fail(error);
    }
  }

  async function remove() {
    if (!leaving) {
      return;
    }

    setPending(true);
    setProblem(null);

    try {
      await send("/api/deploy-keys/delete", { gameId, keyId: leaving.id });
      setKeys((known) => (known ?? []).filter((item) => item.id !== leaving.id));
      deleting.current?.close();
    } catch (error) {
      fail(error);
    }

    setPending(false);
  }

  function make() {
    setName("");
    setPicked(["read", "write"]);
    setSecret(null);
    setProblem(null);
    setOpen("new");
    making.current?.showModal();
  }

  async function copy() {
    if (secret) {
      await navigator.clipboard.writeText(secret);
      setCopied(true);
    }
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Deploy keys</h2>
        {keys && keys.length > 0 && (
          <button className={styles.quietButton} type="button" onClick={make}>
            New key
          </button>
        )}
      </div>

      <p className={styles.hint}>
        A key lets a tool like the Ansekai CLI change the code of this game: plugins, room templates and loops, with the scopes picked here. It reaches nothing else of the game or your account.
      </p>

      {keys && keys.length > 0 && (
        <ul className={styles.deployList}>
          {keys.map((key) => (
            <li key={key.id} className={styles.deployRow}>
              <div>
                <b>{key.name}</b>
                <code>{key.prefix}…</code>
              </div>
              <div className={styles.rateChips} role="group" aria-label={`Scopes of ${key.name}`}>
                {scopes.map((scope) => (
                  <button
                    key={scope.id}
                    type="button"
                    aria-pressed={key.scopes.includes(scope.id)}
                    disabled={key.scopes.length === 1 && key.scopes.includes(scope.id)}
                    title={scope.title}
                    onClick={() => void toggle(key, scope.id)}
                  >
                    {scope.label}
                  </button>
                ))}
              </div>
              <small>Last used {when(key.lastUsedAt)}</small>
              <button
                className={styles.quietButton}
                type="button"
                onClick={() => {
                  setLeaving(key);
                  setProblem(null);
                  setOpen("delete");
                  deleting.current?.showModal();
                }}
              >
                Delete
              </button>
            </li>
          ))}
        </ul>
      )}

      {keys && keys.length === 0 && (
        <Empty
          icon={
            <>
              <circle cx="8" cy="15" r="4" />
              <path d="M11 12l8-8M16 7l3 3M14 9l2 2" />
            </>
          }
          title="No keys yet"
          action={
            <button type="button" onClick={make}>
              Make the first one
            </button>
          }
        >
          The CLI, your CI and the editor plugins sign in with one. It is shown a single time, so keep it somewhere safe.
        </Empty>
      )}
      {problem && open === null && <p className={styles.error}>{problem}</p>}

      <dialog ref={making} className={styles.smallModal} aria-labelledby="deploy-new" onClose={() => setOpen(null)}>
        {secret ? (
          <div>
            <h3 id="deploy-new">Copy the key now</h3>
            <p className={styles.deleteNote}>It shows only this once, Ansekai keeps a hash of it. Put it in the secrets of your CI or in your shell:</p>
            <code className={`${styles.key} ${styles.deploySecret}`}>{secret}</code>
            <pre className={styles.snippet}>{`export ANSEKAI_DEPLOY_KEY=${secret.slice(0, 18)}…\nnpx ansekai push`}</pre>
            <div className={styles.modalActions}>
              <button className={styles.quietButton} type="button" onClick={() => void copy()}>
                {copied ? "Copied" : "Copy key"}
              </button>
              <button className={styles.quietButton} type="button" onClick={() => making.current?.close()}>
                Done
              </button>
            </div>
          </div>
        ) : (
          <form onSubmit={create}>
            <h3 id="deploy-new">New deploy key</h3>
            <label className={styles.deleteNote}>
              Name
              <input value={name} maxLength={60} required autoFocus placeholder="GitHub Actions" onChange={(event) => setName(event.target.value)} />
            </label>
            <p className={styles.deleteNote}>What it may do, you can change it later:</p>
            <div className={styles.rateChips} role="group" aria-label="Scopes">
              {scopes.map((scope) => (
                <button
                  key={scope.id}
                  type="button"
                  aria-pressed={picked.includes(scope.id)}
                  title={scope.title}
                  onClick={() => setPicked((known) => (known.includes(scope.id) ? known.filter((item) => item !== scope.id) : [...known, scope.id]))}
                >
                  {scope.label}
                </button>
              ))}
            </div>

            {problem && (
              <p className={styles.deleteError} role="alert">
                {problem}
              </p>
            )}

            <div className={styles.modalActions}>
              <button className={styles.quietButton} type="button" onClick={() => making.current?.close()}>
                Cancel
              </button>
              <button className={styles.quietButton} type="submit" disabled={pending || picked.length === 0}>
                {pending ? "Making…" : "Make key"}
              </button>
            </div>
          </form>
        )}
      </dialog>

      <dialog ref={deleting} className={styles.smallModal} aria-labelledby="deploy-delete" onClose={() => setOpen(null)}>
        <h3 id="deploy-delete">Delete {leaving?.name}?</h3>
        <p className={styles.deleteNote}>Tools that use it stop at once. This can&apos;t be undone.</p>

        {problem && (
          <p className={styles.deleteError} role="alert">
            {problem}
          </p>
        )}

        <div className={styles.modalActions}>
          <button className={styles.quietButton} type="button" onClick={() => deleting.current?.close()}>
            Cancel
          </button>
          <button className={styles.dangerButton} type="button" disabled={pending} onClick={() => void remove()}>
            Delete key
          </button>
        </div>
      </dialog>
    </section>
  );
}
