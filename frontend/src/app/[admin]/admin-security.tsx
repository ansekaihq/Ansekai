"use client";

import { useEffect, useState, type FormEvent } from "react";

import { QrCode } from "@/components/qr-code";
import { spendCode } from "@/lib/app-code";
import type { dictionaries } from "@/lib/i18n";

import { useAdmin } from "./admin-calls";
import styles from "./forms.module.css";
import { Said, Tag, WaitingCard } from "./forms";
import own from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

type State = { enabled: boolean; recoveryLeft: number };

// The second step of the admin: an authenticator app, and recovery codes for when the phone is gone
export function AdminSecurity({ words, onEnabled }: { words: Words; onEnabled?: () => void }) {
  const admin = useAdmin();
  const [state, setState] = useState<State | null>(null);
  const [missing, setMissing] = useState(false);
  const [setup, setSetup] = useState<{ secret: string; uri: string } | null>(null);
  const [codes, setCodes] = useState<string[]>([]);
  const [code, setCode] = useState("");
  const [password, setPassword] = useState("");
  const [status, setStatus] = useState("");
  const [problem, setProblem] = useState(false);

  useEffect(() => {
    void admin.get<State>("/api/admin/second-factor").then(({ ok, body }) => (ok && body ? setState(body) : setMissing(true)));
  }, [admin]);

  async function post(route: string, body: object) {
    setStatus(words.saving);
    setProblem(false);

    const answer = await admin.post<State & { secret?: string; uri?: string; recoveryCodes?: string[] }>(`/api/admin/second-factor${route}`, body);
    const errors: Record<string, string> = {
      wrong_code: words.secondWrong,
      too_many_tries: words.secondLocked,
      wrong_password: words.secondWrongPassword,
      too_many_logins: words.secondPasswordLocked,
    };

    setStatus("");

    if (answer.ok && answer.body) {
      setCode("");
      return answer.body;
    }

    if (!answer.cancelled) {
      setStatus(errors[answer.body?.error ?? ""] ?? words.failed);
      setProblem(true);
    }

    return null;
  }

  async function start(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const answer = await post("/start", { password });

    if (answer?.secret && answer.uri) {
      setPassword("");
      setSetup({ secret: answer.secret, uri: answer.uri });
    }
  }

  // Turning it off and new recovery codes are critical changes: with the gate their dialog asks for everything, without it the form has a code of its own
  async function submit(event: FormEvent<HTMLFormElement>, route: "/confirm" | "/disable" | "/recovery") {
    event.preventDefault();

    const answer = await post(route, admin.gate && route !== "/confirm" ? {} : { code });

    if (!answer) {
      return;
    }

    if (route === "/confirm") {
      spendCode(code);
    }

    // Nothing of the admin side opens for an admin without a second step, every page of it leads to setting it up again
    if (admin.gate && !answer.enabled) {
      window.location.reload();
      return;
    }

    setState({ enabled: answer.enabled, recoveryLeft: answer.recoveryLeft });
    setSetup(null);

    if (answer.enabled) {
      onEnabled?.();
    }

    setCodes(answer.recoveryCodes ?? []);
  }

  if (!state) {
    return <WaitingCard title={words.second} failed={missing} words={words} />;
  }

  const codeField = (label: string) => (
    <label className={styles.field}>
      <span>{label}</span>
      <input value={code} autoComplete="one-time-code" maxLength={24} required placeholder="123 456" onChange={(event) => setCode(event.target.value)} />
    </label>
  );

  const statusLine = <Said text={status} problem={problem} />;

  return (
    <section className={styles.card}>
      <div className={styles.head}>
        <h2>{words.second}</h2>
        <Tag tone={state.enabled ? "good" : "bad"}>{state.enabled ? words.secondStates.on : words.secondStates.off}</Tag>
      </div>
      <p className={styles.soft}>{words.secondText}</p>

      {codes.length > 0 && (
        <div className={styles.field}>
          <span>{words.secondRecovery}</span>
          <pre className={own.codes}>{codes.join("\n")}</pre>
          <small>{words.secondRecoveryHint}</small>
          <div className={styles.acts}>
            <button className={styles.dark} type="button" onClick={() => void navigator.clipboard?.writeText(codes.join("\n"))}>
              {words.secondCopy}
            </button>
            <button className={styles.quiet} type="button" onClick={() => setCodes([])}>
              {words.secondSaved}
            </button>
          </div>
        </div>
      )}

      {!state.enabled && !setup && (
        <form className={styles.form} onSubmit={(event) => void start(event)}>
          <div className={styles.one}>
            <label className={styles.field}>
              <span>{words.secondPassword}</span>
              <input type="password" value={password} autoComplete="current-password" required maxLength={128} onChange={(event) => setPassword(event.target.value)} />
            </label>
            <button className={styles.dark} type="submit">
              {words.secondStart}
            </button>
          </div>
          {statusLine}
        </form>
      )}

      {setup && (
        <form className={styles.form} onSubmit={(event) => void submit(event, "/confirm")}>
          <p className={styles.soft}>{words.secondScan}</p>
          <div className={own.qr}>
            <QrCode value={setup.uri} label={words.secondQr} />
          </div>
          <p className={styles.soft}>
            <a href={setup.uri}>{words.secondOpen}</a>
          </p>
          <div className={styles.field}>
            <span>{words.secondKey}</span>
            <code className={own.codes}>{setup.secret.match(/.{1,4}/g)?.join(" ")}</code>
          </div>
          {codeField(words.gate.appCode)}
          <div className={styles.acts}>
            <button className={styles.dark} type="submit">
              {words.secondConfirm}
            </button>
            {statusLine}
          </div>
        </form>
      )}

      {state.enabled && (
        <form className={styles.form} onSubmit={(event) => void submit(event, (event.nativeEvent as SubmitEvent).submitter?.getAttribute("value") === "disable" ? "/disable" : "/recovery")}>
          <p className={styles.soft}>{(admin.gate ? words.secondOnGate : words.secondOn).replace("{count}", String(state.recoveryLeft))}</p>
          {!admin.gate && codeField(words.secondCode)}
          <div className={styles.acts}>
            <button className={styles.quiet} type="submit" value="recovery">
              {words.secondNewCodes}
            </button>
            <button className={styles.danger} type="submit" value="disable">
              {words.secondDisable}
            </button>
            {statusLine}
          </div>
        </form>
      )}
    </section>
  );
}
