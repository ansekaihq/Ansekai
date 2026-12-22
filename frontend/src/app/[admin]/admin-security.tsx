"use client";

import { useEffect, useState, type FormEvent } from "react";

import { QrCode } from "@/components/qr-code";
import type { dictionaries } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

type State = { enabled: boolean; recoveryLeft: number };

// The second step of the admin: an authenticator app, and recovery codes for when the phone is gone
export function AdminSecurity({ words, adminPath, onEnabled }: { words: Words; adminPath: string; onEnabled?: () => void }) {
  const [state, setState] = useState<State | null>(null);
  const [setup, setSetup] = useState<{ secret: string; uri: string } | null>(null);
  const [codes, setCodes] = useState<string[]>([]);
  const [code, setCode] = useState("");
  const [password, setPassword] = useState("");
  const [status, setStatus] = useState("");
  const [problem, setProblem] = useState(false);

  useEffect(() => {
    void fetch("/api/admin/second-factor", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: State | null) => setState(body));
  }, [adminPath]);

  async function post(route: string, body: object) {
    setStatus(words.saving);
    setProblem(false);

    try {
      const response = await fetch(`/api/admin/second-factor${route}`, {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(body),
      });
      const answer = (await response.json().catch(() => ({}))) as State & { secret?: string; uri?: string; recoveryCodes?: string[]; error?: string };
      const errors: Record<string, string> = {
        wrong_code: words.secondWrong,
        too_many_tries: words.secondLocked,
        wrong_password: words.secondWrongPassword,
        too_many_logins: words.secondPasswordLocked,
      };

      if (!response.ok) {
        setStatus(errors[answer.error ?? ""] ?? words.failed);
        setProblem(true);
        return null;
      }

      setStatus("");
      setCode("");
      return answer;
    } catch {
      setStatus(words.failed);
      setProblem(true);
      return null;
    }
  }

  async function start(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const answer = await post("/start", { password });

    if (answer?.secret && answer.uri) {
      setPassword("");
      setSetup({ secret: answer.secret, uri: answer.uri });
    }
  }

  async function submit(event: FormEvent<HTMLFormElement>, route: "/confirm" | "/disable" | "/recovery") {
    event.preventDefault();
    const answer = await post(route, { code });

    if (answer) {
      setState({ enabled: answer.enabled, recoveryLeft: answer.recoveryLeft });
      setSetup(null);

      if (answer.enabled) {
        onEnabled?.();
      }

      setCodes(answer.recoveryCodes ?? []);
    }
  }

  if (!state) {
    return null;
  }

  const codeField = (
    <label className={styles.field}>
      <span>{words.secondCode}</span>
      <input value={code} autoComplete="one-time-code" maxLength={12} required placeholder="123 456" onChange={(event) => setCode(event.target.value)} />
    </label>
  );

  const statusLine = (
    <span role={problem ? "alert" : "status"} className={problem ? styles.problem : undefined}>
      {status}
    </span>
  );

  return (
    <section className={styles.card}>
      <h2>{words.second}</h2>
      <p className={styles.hint}>{words.secondText}</p>

      {codes.length > 0 && (
        <div className={styles.field}>
          <span>{words.secondRecovery}</span>
          <pre className={styles.codes}>{codes.join("\n")}</pre>
          <small className={styles.hint}>{words.secondRecoveryHint}</small>
          <div className={styles.saveRow}>
            <button className="button" type="button" onClick={() => void navigator.clipboard?.writeText(codes.join("\n"))}>
              {words.secondCopy}
            </button>
            <button className="button" type="button" onClick={() => setCodes([])}>
              {words.secondSaved}
            </button>
          </div>
        </div>
      )}

      {!state.enabled && !setup && (
        <form onSubmit={(event) => void start(event)}>
          <p className={styles.problem}>{words.secondOff}</p>
          <label className={styles.field}>
            <span>{words.secondPassword}</span>
            <input type="password" value={password} autoComplete="current-password" required maxLength={128} onChange={(event) => setPassword(event.target.value)} />
          </label>
          <div className={styles.saveRow}>
            <button className="button" type="submit">
              {words.secondStart}
            </button>
            {statusLine}
          </div>
        </form>
      )}

      {setup && (
        <form onSubmit={(event) => void submit(event, "/confirm")}>
          <p className={styles.hint}>{words.secondScan}</p>
          <div className={styles.qr}>
            <QrCode value={setup.uri} label={words.secondQr} />
          </div>
          <p>
            <a href={setup.uri}>{words.secondOpen}</a>
          </p>
          <div className={styles.field}>
            <span>{words.secondKey}</span>
            <code className={styles.codes}>{setup.secret.match(/.{1,4}/g)?.join(" ")}</code>
          </div>
          {codeField}
          <div className={styles.saveRow}>
            <button className="button" type="submit">
              {words.secondConfirm}
            </button>
            {statusLine}
          </div>
        </form>
      )}

      {state.enabled && (
        <form onSubmit={(event) => void submit(event, (event.nativeEvent as SubmitEvent).submitter?.getAttribute("value") === "disable" ? "/disable" : "/recovery")}>
          <p className={styles.hint}>{words.secondOn.replace("{count}", String(state.recoveryLeft))}</p>
          {codeField}
          <div className={styles.saveRow}>
            <button className="button" type="submit" value="recovery">
              {words.secondNewCodes}
            </button>
            <button className="button" type="submit" value="disable">
              {words.secondDisable}
            </button>
            {statusLine}
          </div>
        </form>
      )}
    </section>
  );
}
