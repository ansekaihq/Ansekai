"use client";

import { useEffect, useState, type FormEvent } from "react";

import { isSpent, secondsToNextCode, spendCode } from "@/lib/app-code";
import { dictionaries, type Language } from "@/lib/i18n";

import styles from "./forms.module.css";
import { Said, WaitingCard } from "./forms";
import { AppCodeInput } from "./gate-parts";
import { useAdmin } from "./admin-calls";

type Words = (typeof dictionaries)["en"]["admin"];

// Null while nobody knows, an empty text is an admin without an email
function useAdminEmail() {
  const admin = useAdmin();
  const [email, setEmail] = useState<string | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    void admin.get<{ user?: { email?: string | null } }>("/api/auth/me").then(({ ok, body }) => (ok && body ? setEmail(body.user?.email ?? "") : setFailed(true)));
  }, [admin]);

  return { email, failed, setEmail };
}

type CardProps = { words: Words; language: Language; email: string; onChanged: (email: string) => void };

// The email of the admin: made without one in an older setup, payments, the codes and the mails of the site need it
// A new email is kept once the code sent to it comes back
function EmailCard({ words, language, email, onChanged }: CardProps) {
  const admin = useAdmin();
  const errors = dictionaries[language].setup.errors;
  const [secondStep, setSecondStep] = useState(false); // With one on, a password that was stolen can't move the codes of the admin side to another inbox
  const [typed, setTyped] = useState("");
  const [password, setPassword] = useState("");
  const [second, setSecond] = useState("");
  const [ticket, setTicket] = useState("");
  const [code, setCode] = useState("");
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  useEffect(() => {
    void admin.get<{ enabled?: boolean }>("/api/admin/second-factor").then(({ body }) => setSecondStep(body?.enabled === true));
  }, [admin]);

  async function post(path: string, body: object) {
    setPending(true);
    setMessage(null);

    const answer = await admin.post<{ email?: string; code?: { ticket: string; email: string } }>(path, body);

    setPending(false);

    if (answer.ok) {
      return answer.body;
    }

    if (!answer.cancelled) {
      setMessage({ text: (answer.body?.error && errors[answer.body.error]) || (answer.status === 429 && errors.too_many_logins) || words.failed, problem: true });
    }

    return null;
  }

  async function send(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (secondStep && isSpent(second)) {
      setSecond("");
      setMessage({ text: dictionaries[language].admin.gate.spent.replace("{seconds}", String(secondsToNextCode())), problem: true });
      return;
    }

    // The password says the admin asks for it, a session alone can't move the account to another inbox
    const answer = await post("/api/account/email", { email: typed, password, ...(secondStep ? { second } : {}) });

    setSecond("");

    if (answer?.code) {
      spendCode(second);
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
      onChanged(answer.email);
      setTicket("");
      setTyped("");
      setMessage({ text: words.adminEmailSaved, problem: false });
    }
  }

  return (
    <section className={styles.card}>
      <div className={styles.head}>
        <h2>{words.adminEmail}</h2>
        <b>{email || words.adminEmailNone}</b>
      </div>
      {!email && <p className={styles.problem}>{words.adminEmailMissing}</p>}
      <p className={styles.soft}>{words.adminEmailText}</p>

      {ticket ? (
        <form className={styles.one} onSubmit={confirm}>
          <label className={styles.field}>
            <span>{words.adminEmailCode}</span>
            <input autoComplete="one-time-code" autoCapitalize="characters" spellCheck={false} required pattern="[0-9A-Za-z \-]{8,10}" maxLength={10} value={code} onChange={(event) => setCode(event.target.value)} />
          </label>
          <button className={styles.dark} type="submit" disabled={pending}>
            {words.adminEmailConfirm}
          </button>
        </form>
      ) : (
        <form className={styles.pair} data-fields={secondStep ? 3 : 2} onSubmit={send}>
          <label className={styles.field}>
            <span>{words.adminEmailNew}</span>
            <input type="email" autoComplete="email" required maxLength={254} value={typed} onChange={(event) => setTyped(event.target.value)} />
          </label>
          <label className={styles.field}>
            <span>{words.adminEmailPassword}</span>
            <input type="password" autoComplete="current-password" required maxLength={128} value={password} onChange={(event) => setPassword(event.target.value)} />
          </label>
          {secondStep && (
            <label className={styles.field}>
              <span>{words.adminEmailSecond}</span>
              <AppCodeInput pattern="[0-9]{3} [0-9]{3}" value={second} onValue={setSecond} />
            </label>
          )}
          <button className={styles.dark} type="submit" disabled={pending}>
            {words.adminEmailSend}
          </button>
        </form>
      )}

      {message && <Said text={message.text} problem={message.problem} />}
    </section>
  );
}

export function AdminEmail({ words, language }: { words: Words; language: Language }) {
  const { email, failed, setEmail } = useAdminEmail();

  return email === null ? <WaitingCard title={words.adminEmail} failed={failed} words={words} /> : <EmailCard words={words} language={language} email={email} onChanged={setEmail} />;
}

// On every other page of the admin side until the admin has an email: no critical change can be confirmed before
export function AdminEmailMissing({ words, language }: { words: Words; language: Language }) {
  const { email, setEmail } = useAdminEmail();
  const [wasMissing, setWasMissing] = useState(false); // The card stays and says that it worked

  if (email === null || (email && !wasMissing)) {
    return null;
  }

  return (
    <EmailCard
      words={words}
      language={language}
      email={email}
      onChanged={(next) => {
        setWasMissing(true);
        setEmail(next);
      }}
    />
  );
}
