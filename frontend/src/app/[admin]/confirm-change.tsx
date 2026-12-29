"use client";

import { useEffect, useId, useRef, useState, type FormEvent } from "react";

import { isSpent, secondsToNextCode, spendCode } from "@/lib/app-code";
import { dictionaries, type Language } from "@/lib/i18n";

import { cancelledAnswer, sendChange, type AdminAnswer, type Change } from "./change";
import { AppCodeInput, MailCodeInput, useMailWait, waitText } from "./gate-parts";
import styles from "./gate.module.css";

type Ticket = { ticket: string; email: string; minutes: number; sentAt: number };
type Problem = { field: "password" | "second" | "code" | null; text: string };

type ConfirmChangeProps = {
  adminPath: string;
  language: Language;
  change: Change;
  words: string[]; // What the change does, written by the server
  onDone: (answer: AdminAnswer) => void;
};

/** Asks for the password, the app and the mail before a critical change, and sends the change itself once they are right. */
export function ConfirmChange({ adminPath, language, change, words, onDone }: ConfirmChangeProps) {
  const text = dictionaries[language].admin.gate;
  const [told, setTold] = useState(words);
  const [password, setPassword] = useState("");
  const [second, setSecond] = useState("");
  const [code, setCode] = useState("");
  const [ticket, setTicket] = useState<Ticket | null>(null);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<Problem | null>(null);
  const [notice, setNotice] = useState("");
  const [ranBefore, setRanBefore] = useState(false); // It ran, and its answer never came
  const modal = useRef<HTMLDialogElement>(null);
  const form = useRef<HTMLFormElement>(null);
  const result = useRef<AdminAnswer>(cancelledAnswer);
  const left = useMailWait(ticket?.sentAt ?? null);
  const id = useId();
  // Who lost the phone turns the second step off with a code that was printed for this day
  const recovery = change.path === "/api/admin/second-factor/disable";

  // A long list of what happens scrolls, and a browser gives a dialog that opens to the first thing that does. The password is what comes next
  useEffect(() => {
    modal.current?.showModal();
    form.current?.querySelector<HTMLInputElement>('[name="password"]')?.focus();
  }, []);

  // Closing gives the focus back to the button that started it, so every way out goes through it
  function finish(answer: AdminAnswer) {
    result.current = answer;
    modal.current?.close();
  }

  // The field that was wrong is the next one to type in
  useEffect(() => {
    if (problem?.field) {
      form.current?.querySelector<HTMLInputElement>(`[name="${problem.field}"]`)?.focus();
    }
  }, [problem]);

  const refuse = (field: Problem["field"], words: string) => setProblem({ field, text: words });

  // The first two again, the password is still there
  function startOver(why: string) {
    setTicket(null);
    setCode("");
    setSecond("");
    setProblem(null);
    setNotice(why);
  }

  async function ask(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (isSpent(second)) {
      setSecond("");
      refuse("second", text.spent.replace("{seconds}", String(secondsToNextCode())));
      return;
    }

    setPending(true);
    setProblem(null);
    setNotice("");

    const answer = await sendChange<{ ticket: string; words?: string[]; email: string; minutes: number }>(adminPath, {
      path: "/api/admin/confirm",
      body: { path: change.path, body: change.body instanceof Blob ? {} : change.body, password, second },
    });
    const error = answer.body?.error ?? "";

    setPending(false);

    if (answer.ok && answer.body) {
      spendCode(second);
      setTicket({ ticket: answer.body.ticket, email: answer.body.email, minutes: answer.body.minutes, sentAt: Date.now() });
      setTold(answer.body.words?.length ? answer.body.words : told);
      setCode("");
      return;
    }

    if (error === "wrong_password") {
      setPassword("");
      refuse("password", text.wrongPassword);
    } else if (error === "wrong_code") {
      setSecond("");
      refuse("second", text.wrongApp);
    } else if (error === "too_many_tries" || error === "too_many_mails") {
      setSecond("");
      refuse(null, text[error === "too_many_tries" ? "tooManyTries" : "tooManyMails"].replace("{time}", waitText(answer.body?.retryAfter, language)));
    } else if (answer.status === 0 || answer.status >= 500) {
      setSecond("");
      refuse(null, answer.status === 0 ? text.offline : text.failed);
    } else {
      // The change itself can't be done, its form says why
      finish(answer);
    }
  }

  async function confirm(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (!ticket) {
      return;
    }

    setPending(true);
    setProblem(null);

    const answer = await sendChange(adminPath, change, `${ticket.ticket}.${code}`);
    const error = answer.body?.error ?? "";

    setPending(false);

    if (answer.status === 0) {
      refuse(null, text.offline);
    } else if (answer.status === 401 && error === "wrong_code") {
      refuse("code", text.wrongMail);
    } else if (answer.status === 410 && error === "code_expired") {
      startOver(text.expired);
    } else if (answer.status === 409 && error === "confirm_changed") {
      startOver(text.changed);
    } else if (answer.status === 409 && error === "confirm_done") {
      setRanBefore(true);
    } else if (answer.status === 403 && error === "confirm_required") {
      startOver(text.expired);
    } else {
      finish(answer);
    }
  }

  const problemOf = (field: Problem["field"]) =>
    problem?.field === field && (
      <p className={styles.problem} id={`${id}-problem`} role="alert">
        {problem.text}
      </p>
    );
  const wrongField = (field: Problem["field"]) => (problem?.field === field ? { "aria-invalid": true, "aria-describedby": `${id}-problem` } : {});

  // What the page shows is from before. It can be loaded again, or stay for what was typed on it and isn't saved yet
  if (ranBefore) {
    return (
      <dialog ref={modal} className={styles.dialog} aria-labelledby={`${id}-title`} onClose={() => onDone(cancelledAnswer)}>
        <div className={styles.form}>
          <h2 id={`${id}-title`}>{text.ranTitle}</h2>
          <p className={styles.soft} role="status">
            {text.ranText}
          </p>
          <div className={styles.end}>
            <button className={styles.quiet} type="button" onClick={() => modal.current?.close()}>
              {text.ranStay}
            </button>
            <button className={styles.dark} type="button" autoFocus onClick={() => window.location.reload()}>
              {text.ranLook}
            </button>
          </div>
        </div>
      </dialog>
    );
  }

  return (
    <dialog
      ref={modal}
      className={styles.dialog}
      aria-labelledby={`${id}-title`}
      onCancel={(event) => {
        // The change may be running already
        if (pending) {
          event.preventDefault();
        }
      }}
      onClose={() => onDone(result.current)}
    >
      <form ref={form} className={styles.form} onSubmit={(event) => void (ticket ? confirm(event) : ask(event))} aria-busy={pending}>
        <h2 id={`${id}-title`}>{ticket ? text.mailTitle : text.title}</h2>
        <p className={styles.soft}>{text.step.replace("{step}", ticket ? "2" : "1")}</p>

        {told.length > 0 && (
          <ul className={styles.what}>
            {told.map((line) => (
              <li key={line}>{line}</li>
            ))}
          </ul>
        )}

        {notice && (
          <p className={styles.notice} role="status">
            {notice}
          </p>
        )}

        {ticket ? (
          <>
            <label className={styles.field}>
              <span>{text.sentTo.replace("{email}", () => ticket.email)}</span>
              <MailCodeInput className={styles.cells} key={ticket.ticket} name="code" autoFocus value={code} onValue={setCode} {...wrongField("code")} />
            </label>
            {problemOf("code")}
            {problemOf(null)}
            <p className={styles.soft}>
              {text.only.replace("{minutes}", String(ticket.minutes))}{" "}
              {left > 0 ? (
                text.againIn.replace("{seconds}", String(left))
              ) : (
                <button className={styles.link} type="button" disabled={pending} onClick={() => startOver(text.nextCode)}>
                  {text.again}
                </button>
              )}
            </p>
          </>
        ) : (
          <>
            <label className={styles.field}>
              <span>{text.password}</span>
              <input type="password" name="password" autoComplete="current-password" required maxLength={128} autoFocus={password === ""} value={password} onChange={(event) => setPassword(event.target.value)} {...wrongField("password")} />
            </label>
            {problemOf("password")}
            <label className={styles.field}>
              <span>{recovery ? text.appOrRecovery : text.appCode}</span>
              {recovery ? (
                <input className={styles.cells} type="text" name="second" autoComplete="off" required maxLength={24} value={second} onChange={(event) => setSecond(event.target.value)} {...wrongField("second")} />
              ) : (
                <AppCodeInput className={styles.cells} name="second" pattern="[0-9]{3} [0-9]{3}" autoFocus={password !== ""} value={second} onValue={setSecond} {...wrongField("second")} />
              )}
            </label>
            {problemOf("second")}
            {problemOf(null)}
            <p className={styles.soft}>
              {text.once} {text.thenMail}
            </p>
          </>
        )}

        <div className={styles.end}>
          <button className={styles.quiet} type="button" disabled={pending} onClick={() => modal.current?.close()}>
            {text.cancel}
          </button>
          <button className={styles.dark} type="submit" disabled={pending}>
            {pending ? text.waiting : ticket ? text.confirm : text.next}
          </button>
        </div>
      </form>
    </dialog>
  );
}
