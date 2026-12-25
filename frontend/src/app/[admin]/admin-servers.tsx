"use client";

import { useEffect, useState, type FormEvent } from "react";

import type { Dictionary, Language } from "@/lib/i18n";
import type { NetworkInvite } from "@/lib/site-fetch";

import styles from "./admin.module.css";

type Words = Dictionary["admin"];

// What the databases of one server say, null while nobody knows: the server didn't answer or runs a build from before this
export type DatabaseState = { postgres: boolean | null; scylla: boolean | null; scyllaProblem: string; rests?: Rest[] } | null;
// A game, or an account with all of its games, whose code rests on a server that ended with it. The time is in seconds
export type Rest = { game: string; account: string; name: string; until: number };
export type Databases = { members: Record<string, DatabaseState>; scylla: { configured: boolean; user: string; passwordSet: boolean } };

// Which databases every server reaches, asked again now and then: the main asks each node for it
export function useDatabases(adminPath: string) {
  const [databases, setDatabases] = useState<Databases | null>(null);
  const [asked, setAsked] = useState(0);

  useEffect(() => {
    let gone = false;

    async function ask() {
      try {
        const response = await fetch("/api/admin/network/databases", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

        if (response.ok && !gone) {
          setDatabases((await response.json()) as Databases);
        }
      } catch {
        // The last answer stays until the next one
      }
    }

    void ask();

    const timer = window.setInterval(() => void ask(), 15000);

    return () => {
      gone = true;
      window.clearInterval(timer);
    };
  }, [adminPath, asked]);

  return { databases, again: () => setAsked((count) => count + 1) };
}

// PostgreSQL and ScyllaDB of one server beside its name
export function DatabasePills({ state, words }: { state: DatabaseState | undefined; words: Words }) {
  if (state === undefined) {
    return null;
  }

  if (state === null) {
    return <small>{words.databasesUnknown}</small>;
  }

  const pills: [string, boolean | null][] = [
    ["PostgreSQL", state.postgres],
    ["ScyllaDB", state.scylla],
  ];

  return (
    <>
      <span className={styles.databases}>
        {pills.map(([name, connected]) => (
          <span key={name} data-state={connected === null ? "off" : connected ? "good" : "bad"}>
            {name}: {connected === null ? words.databaseOff : connected ? words.databaseConnected : words.databaseAway}
          </span>
        ))}
      </span>
      {state.scylla !== null && state.scyllaProblem && <small className={styles.problem}>ScyllaDB: {state.scyllaProblem}</small>}
    </>
  );
}

// Whose code rests on this server because it ended with it, and the way to let it run again when it isn't to blame
export function Rests({ member, state, adminPath, words, language, onLifted }: { member: string; state: DatabaseState | undefined; adminPath: string; words: Words; language: Language; onLifted: () => void }) {
  const [pending, setPending] = useState(false);
  const [failed, setFailed] = useState(false);

  async function lift(rest: Rest) {
    setPending(true);
    setFailed(false);

    try {
      const response = await fetch("/api/admin/network/lift", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ member, game: rest.game, account: rest.account }),
      });

      // One that ended by itself meanwhile is gone from the next answer too
      setFailed(!response.ok && response.status !== 404);
      onLifted();
    } catch {
      setFailed(true);
    }

    setPending(false);
  }

  return (
    <>
      {(state?.rests ?? []).map((rest) => (
        <span key={rest.game || rest.account} className={styles.rest}>
          <small>
            {(rest.game ? words.restOfGame : words.restOfAccount)
              .replace("{name}", rest.name || rest.game || rest.account)
              .replace("{time}", new Date(rest.until * 1000).toLocaleString(language, { dateStyle: "short", timeStyle: "short" }))}
          </small>
          <button type="button" disabled={pending} onClick={() => void lift(rest)}>
            {words.restLift}
          </button>
        </span>
      ))}
      {failed && <small className={styles.problem}>{words.failed}</small>}
    </>
  );
}

// A code for one new server, shown once. Until it is used or its hour is over the list says that it is out there
export function AddServer({ invites, adminPath, words, language }: { invites: NetworkInvite[]; adminPath: string; words: Words; language: Language }) {
  const [name, setName] = useState("");
  const [code, setCode] = useState<{ code: string; expiresAt: string } | null>(null);
  const [copied, setCopied] = useState(false);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [gone, setGone] = useState<string[]>([]);
  const open = invites.filter((invite) => !gone.includes(invite.id));

  function until(time: string) {
    return new Date(time).toLocaleTimeString(language, { hour: "2-digit", minute: "2-digit" });
  }

  async function make(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch("/api/admin/network/invite", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ name: name.trim() }),
      });
      const body = (await response.json().catch(() => null)) as { code?: string; expiresAt?: string; error?: string } | null;

      if (response.ok && body?.code && body.expiresAt) {
        setCode({ code: body.code, expiresAt: body.expiresAt });
        setCopied(false);
        setName("");
      } else {
        setProblem((body?.error && words.codeErrors[body.error]) || words.failed);
      }
    } catch {
      setProblem(words.failed);
    }

    setPending(false);
  }

  async function takeBack(id: string) {
    try {
      const response = await fetch("/api/admin/network/uninvite", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ id }),
      });

      if (response.ok) {
        setGone((current) => [...current, id]);
        setCode(null);
      } else {
        setProblem(words.failed);
      }
    } catch {
      setProblem(words.failed);
    }
  }

  return (
    <section className={styles.card}>
      <h2>{words.addServer}</h2>
      <p className={styles.hint}>{words.addServerText}</p>

      {code ? (
        <>
          <div className={styles.key}>
            <code>{code.code}</code>
            <button className={styles.add} type="button" onClick={() => void navigator.clipboard.writeText(code.code).then(() => setCopied(true))}>
              {copied ? words.copied : words.copy}
            </button>
          </div>
          <p className={styles.hint}>{words.codeOnce.replace("{time}", until(code.expiresAt))}</p>
          <div className={styles.saveRow}>
            <button className={styles.reset} type="button" onClick={() => setCode(null)}>
              {words.codeAnother}
            </button>
          </div>
        </>
      ) : (
        <form className={styles.serverForm} onSubmit={make}>
          <label className={styles.field}>
            <span>{words.codeName}</span>
            <input type="text" autoComplete="off" spellCheck={false} maxLength={253} placeholder="eu-1.example.com" value={name} onChange={(event) => setName(event.target.value)} />
          </label>
          <button className="button" type="submit" disabled={pending}>
            {pending ? words.saving : words.codeMake}
          </button>
        </form>
      )}

      {problem && (
        <p className={styles.problem} role="alert">
          {problem}
        </p>
      )}

      {open.length > 0 && (
        <ul className={styles.openCodes}>
          {open.map((invite) => (
            <li key={invite.id}>
              <span>{(invite.name ? words.codeOpenFor.replace("{name}", invite.name) : words.codeOpen).replace("{time}", until(invite.expiresAt))}</span>
              <button className={styles.removeMember} type="button" onClick={() => void takeBack(invite.id)}>
                {words.codeTakeBack}
              </button>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}

// The login of ScyllaDB: kept locked on the main and handed to every node, nobody types it on each server
export function ScyllaLogin({ databases, adminPath, words, onSaved }: { databases: Databases | null; adminPath: string; words: Words; onSaved: () => void }) {
  const [user, setUser] = useState<string | null>(null);
  const [password, setPassword] = useState("");
  const [status, setStatus] = useState<"saving" | "saved" | "failed" | null>(null);
  const known = databases?.scylla;

  if (!known) {
    return null;
  }

  const name = user ?? known.user;

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setStatus("saving");

    try {
      const response = await fetch("/api/admin/network/scylla", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ user: name.trim(), password }),
      });

      setStatus(response.ok ? "saved" : "failed");

      if (response.ok) {
        setPassword("");
        // The servers log in again now, a moment later they can say how it went
        window.setTimeout(onSaved, 2500);
      }
    } catch {
      setStatus("failed");
    }
  }

  return (
    <section className={styles.card}>
      <h2>{words.scyllaLogin}</h2>
      <p className={styles.hint}>{known.configured ? words.scyllaLoginText : words.scyllaOff}</p>

      <form className={styles.serverForm} onSubmit={save}>
        <label className={styles.field}>
          <span>{words.scyllaUser}</span>
          <input type="text" autoComplete="off" spellCheck={false} maxLength={200} value={name} onChange={(event) => setUser(event.target.value)} />
        </label>
        <label className={styles.field}>
          <span>{words.scyllaPassword}</span>
          <input type="password" autoComplete="new-password" maxLength={200} placeholder={known.passwordSet ? "••••••••" : ""} value={password} onChange={(event) => setPassword(event.target.value)} />
        </label>
        <button className="button" type="submit" disabled={status === "saving" || (name.trim() !== "" && password === "" && !known.passwordSet)}>
          {status === "saving" ? words.saving : words.save}
        </button>
      </form>

      <p className={status === "failed" ? styles.problem : styles.hint} role="status">
        {status === "saved" ? words.scyllaSaved : status === "failed" ? words.failed : words.scyllaPort}
      </p>
    </section>
  );
}
