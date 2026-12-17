"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "./account.module.css";

const problems: Record<string, string> = {
  invalid_email: "That doesn't look like an email address.",
  email_taken: "Another account already uses that email.",
  too_many_codes: "Too many codes were sent to it, wait a little and try again.",
  wrong_code: "That code isn't right, check the mail and try again.",
  code_expired: "That code ran out, ask for a new one.",
  rate_limited: "Too many tries from here, wait a few minutes.",
  password_required: "Type the password of your account.",
  wrong_password: "That password isn't right.",
  too_many_logins: "Too many tries, wait a while and try again.",
  current_code_required: "Type the code sent to your current email too.",
};

// A new email counts once the code sent to it comes back, so nobody moves an account to an address that isn't theirs.
// The password says the owner asks for it, an account of Google alone shows a code sent to its current email instead
export function EmailCard({ email, hasPassword }: { email: string; hasPassword: boolean }) {
  const router = useRouter();
  const [current, setCurrent] = useState(email);
  const [editing, setEditing] = useState(false);
  const [typed, setTyped] = useState("");
  const [password, setPassword] = useState("");
  const [ticket, setTicket] = useState<{ ticket: string; email: string } | null>(null);
  const [oldTicket, setOldTicket] = useState<{ ticket: string; email: string } | null>(null);
  const [code, setCode] = useState("");
  const [currentCode, setCurrentCode] = useState("");
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  async function post(path: string, body: unknown) {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
      const answer = (await response.json().catch(() => ({}))) as {
        error?: string;
        email?: string;
        code?: { ticket: string; email: string };
        current?: { ticket: string; email: string };
      };

      if (!response.ok) {
        setMessage({ text: problems[answer.error ?? ""] ?? "Couldn't do that. Try again.", problem: true });
      }

      setPending(false);
      return response.ok ? answer : null;
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
      setPending(false);
      return null;
    }
  }

  function close() {
    setEditing(false);
    setTicket(null);
    setOldTicket(null);
    setTyped("");
    setPassword("");
    setCode("");
    setCurrentCode("");
  }

  return (
    <section className={styles.card} aria-label="Email">
      <h2>Email</h2>

      {!editing && (
        <div className={styles.row}>
          <span>
            <b>{current}</b>
            <small>Sign in, codes and mails about your games go here.</small>
          </span>
          <button type="button" className={styles.quiet} onClick={() => setEditing(true)}>
            Change
          </button>
        </div>
      )}

      {editing && !ticket && (
        <form
          className={styles.inline}
          onSubmit={(event) => {
            event.preventDefault();
            void post("/api/account/email", hasPassword ? { email: typed, password } : { email: typed }).then((answer) => {
              if (answer?.code) {
                setTicket(answer.code);
                setOldTicket(answer.current ?? null);
                setPassword("");
              }
            });
          }}
        >
          <label htmlFor="new-email">New email</label>
          <div className={styles.field}>
            <input id="new-email" type="email" value={typed} autoComplete="email" required onChange={(event) => setTyped(event.target.value)} />
            {!hasPassword && (
              <button type="submit" className={styles.primary} disabled={pending || typed.trim() === ""}>
                {pending ? "Sending" : "Send codes"}
              </button>
            )}
          </div>
          {hasPassword ? (
            <>
              <label htmlFor="email-password">Your password</label>
              <div className={styles.field}>
                <input
                  id="email-password"
                  type="password"
                  value={password}
                  autoComplete="current-password"
                  required
                  maxLength={128}
                  onChange={(event) => setPassword(event.target.value)}
                />
                <button type="submit" className={styles.primary} disabled={pending || typed.trim() === "" || password === ""}>
                  {pending ? "Sending" : "Send a code"}
                </button>
              </div>
            </>
          ) : (
            <small>A code goes to the new email and one to {current}.</small>
          )}
          <button type="button" className={styles.link} onClick={close}>
            Cancel
          </button>
        </form>
      )}

      {ticket && (
        <form
          className={styles.inline}
          onSubmit={(event) => {
            event.preventDefault();
            const both = oldTicket ? { currentTicket: oldTicket.ticket, currentCode: currentCode.replace(/\D/g, "") } : {};

            void post("/api/account/email/code", { ticket: ticket.ticket, code: code.replace(/\D/g, ""), ...both }).then((answer) => {
              if (answer?.email) {
                setCurrent(answer.email);
                close();
                setMessage({ text: "Your email is changed.", problem: false });
                router.refresh();
              }
            });
          }}
        >
          {oldTicket && (
            <>
              <label htmlFor="email-current-code">The code sent to {oldTicket.email}</label>
              <div className={styles.field}>
                <input
                  id="email-current-code"
                  inputMode="numeric"
                  autoComplete="one-time-code"
                  value={currentCode}
                  required
                  onChange={(event) => setCurrentCode(event.target.value)}
                />
              </div>
            </>
          )}
          <label htmlFor="email-code">The code sent to {ticket.email}</label>
          <div className={styles.field}>
            <input id="email-code" inputMode="numeric" autoComplete="one-time-code" value={code} required onChange={(event) => setCode(event.target.value)} />
            <button
              type="submit"
              className={styles.primary}
              disabled={pending || code.replace(/\D/g, "") === "" || (oldTicket !== null && currentCode.replace(/\D/g, "") === "")}
            >
              {pending ? "Checking" : "Confirm"}
            </button>
          </div>
          <button type="button" className={styles.link} onClick={close}>
            Cancel
          </button>
        </form>
      )}

      {message && (
        <p className={message.problem ? styles.problem : styles.note} role={message.problem ? "alert" : "status"}>
          {message.text}
        </p>
      )}
    </section>
  );
}
