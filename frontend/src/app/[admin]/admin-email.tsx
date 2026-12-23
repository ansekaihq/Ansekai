"use client";

import Link from "next/link";
import { useEffect, useState, type FormEvent } from "react";

import { dictionaries, type Language } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

// The email of the admin: made without one in an older setup, payments and the mails of the site need it
// A new email is kept once the code sent to it comes back
export function AdminEmail({ words, language }: { words: Words; language: Language }) {
  const errors = dictionaries[language].setup.errors;
  const [email, setEmail] = useState<string | null>(null);
  const [typed, setTyped] = useState("");
  const [password, setPassword] = useState("");
  const [ticket, setTicket] = useState("");
  const [code, setCode] = useState("");
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  useEffect(() => {
    void fetch("/api/auth/me", { cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: { user?: { email?: string | null } } | null) => setEmail(body?.user?.email ?? ""));
  }, []);

  async function post(path: string, body: object) {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
      const answer = (await response.json().catch(() => ({}))) as { error?: string; email?: string; code?: { ticket: string; email: string } };

      setPending(false);

      if (!response.ok) {
        setMessage({ text: (answer.error && errors[answer.error]) || words.failed, problem: true });
        return null;
      }

      return answer;
    } catch {
      setPending(false);
      setMessage({ text: words.failed, problem: true });
      return null;
    }
  }

  async function send(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    // The password says the admin asks for it, a session alone can't move the account to another inbox
    const answer = await post("/api/account/email", { email: typed, password });

    if (answer?.code) {
      setTicket(answer.code.ticket);
      setPassword("");
      setCode("");
      setMessage({ text: words.adminEmailSent.replace("{email}", answer.code.email), problem: false });
    }
  }

  async function confirm(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    const answer = await post("/api/account/email/code", { ticket, code });

    if (answer?.email) {
      setEmail(answer.email);
      setTicket("");
      setTyped("");
      setMessage({ text: words.adminEmailSaved, problem: false });
    }
  }

  return (
    <section className={styles.card}>
      <h2>{words.adminEmail}</h2>
      <p className={styles.hint}>{words.adminEmailText}</p>
      <p className={styles.address}>
        <b>{email === null ? "" : email || words.adminEmailNone}</b>
      </p>

      {ticket ? (
        <form className={styles.inline} onSubmit={confirm}>
          <label className={styles.field}>
            <span>{words.adminEmailCode}</span>
            <input autoComplete="one-time-code" autoCapitalize="characters" spellCheck={false} required pattern="[0-9A-Za-z \-]{8,10}" maxLength={10} value={code} onChange={(event) => setCode(event.target.value)} />
          </label>
          <button className="button" type="submit" disabled={pending}>
            {words.adminEmailConfirm}
          </button>
        </form>
      ) : (
        <form className={styles.inline} onSubmit={send}>
          <label className={styles.field}>
            <span>{words.adminEmailNew}</span>
            <input type="email" autoComplete="email" required maxLength={254} value={typed} onChange={(event) => setTyped(event.target.value)} />
          </label>
          <label className={styles.field}>
            <span>{words.adminEmailPassword}</span>
            <input
              type="password"
              autoComplete="current-password"
              required
              maxLength={128}
              value={password}
              onChange={(event) => setPassword(event.target.value)}
            />
          </label>
          <button className="button" type="submit" disabled={pending}>
            {words.adminEmailSend}
          </button>
        </form>
      )}

      {message && (
        <p className={message.problem ? styles.problem : styles.hint} role={message.problem ? "alert" : "status"}>
          {message.text}
        </p>
      )}
    </section>
  );
}

// On every page of the admin side until the admin has an email
export function AdminEmailMissing({ words, adminPath }: { words: Words; adminPath: string }) {
  const [missing, setMissing] = useState(false);

  useEffect(() => {
    void fetch("/api/auth/me", { cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: { user?: { email?: string | null } } | null) => setMissing(body !== null && !body.user?.email));
  }, []);

  if (!missing) {
    return null;
  }

  return (
    <p className={styles.note} role="status">
      <Link href={`/${adminPath}/setup`}>{words.adminEmailMissing}</Link>
    </p>
  );
}
