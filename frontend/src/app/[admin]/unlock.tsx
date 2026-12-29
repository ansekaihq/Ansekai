"use client";

import Image from "next/image";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, type FormEvent } from "react";

import { Logo } from "@/components/logo";
import { isSpent, secondsToNextCode, spendCode } from "@/lib/app-code";
import { dictionaries } from "@/lib/i18n";
import { pictureAlt } from "@/lib/site-data";
import type { LockedState } from "@/lib/site-fetch";

import login from "../login/login.module.css";
import { CodeBoxes, CodeWindow } from "../login/second-step";
import { sendChange } from "./change";
import { MailCodeInput, useMailWait, waitText } from "./gate-parts";
import gate from "./gate.module.css";

type UnlockFormProps = {
  state: LockedState;
  onOpen: () => void;
  onTyping?: (hidden: boolean) => void; // The mascot of the page looks away while a password is typed
  leave: { label: string; action: () => void };
};

// The password and the app first, then the code of the mail. Who gave the first two a moment ago at the sign in only gets the mail
function UnlockForm({ state, onOpen, onTyping, leave }: UnlockFormProps) {
  const text = dictionaries[state.language].admin.gate;
  const words = dictionaries[state.language].login;
  const [first, setFirst] = useState(state.needs.includes("password") || state.needs.includes("second"));
  const [password, setPassword] = useState("");
  const [second, setSecond] = useState("");
  const [code, setCode] = useState("");
  const [ticket, setTicket] = useState<{ ticket: string; email: string; minutes: number; sentAt: number } | null>(null);
  const [showPassword, setShowPassword] = useState(false);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<{ field: "password" | "code" | null; text: string } | null>(null);
  const [notice, setNotice] = useState("");
  const form = useRef<HTMLFormElement>(null);
  const left = useMailWait(ticket?.sentAt ?? null);
  const email = ticket?.email ?? state.email ?? "";

  // The field that was wrong is the next one to type in
  useEffect(() => {
    if (problem?.field) {
      form.current?.querySelector<HTMLInputElement>(`[name="${problem.field}"]`)?.focus();
    }
  }, [problem]);

  function said(error: string, status: number, retryAfter: number | undefined, wrongCode: string) {
    const known: Record<string, string> = {
      wrong_password: text.wrongPassword,
      wrong_code: wrongCode,
      code_expired: text.expired,
      too_many_tries: text.tooManyTries.replace("{time}", waitText(retryAfter, state.language)),
      too_many_mails: text.tooManyMails.replace("{time}", waitText(retryAfter, state.language)),
    };

    setProblem({ field: error === "wrong_password" ? "password" : error === "wrong_code" ? "code" : null, text: status === 0 ? text.offline : (known[error] ?? text.failed) });
  }

  async function ask(digits: string) {
    if (pending) {
      return;
    }

    if (first && isSpent(digits)) {
      setSecond("");
      setProblem({ field: "code", text: text.spent.replace("{seconds}", String(secondsToNextCode())) });
      return;
    }

    setPending(true);
    setProblem(null);
    setNotice("");

    const answer = await sendChange<{ ticket?: string; email?: string; minutes?: number; unlocked?: boolean }>(state.adminPath, { path: "/api/admin/unlock", body: first ? { password, second: digits } : {} });

    // Each code of the app works once, the next try needs the next one
    setSecond("");

    if (answer.ok && first) {
      spendCode(digits);
    }

    if (answer.ok && answer.body?.unlocked) {
      onOpen();
      return;
    }

    setPending(false);

    if (answer.ok && answer.body?.ticket) {
      setTicket({ ticket: answer.body.ticket, email: answer.body.email ?? email, minutes: answer.body.minutes ?? 10, sentAt: Date.now() });
      setCode("");
      return;
    }

    // Only the mail was left, and the sign in is too long ago for that by now: all three from here on
    if (!first && (answer.body?.error === "wrong_password" || answer.body?.error === "wrong_code")) {
      setTicket(null);
      setFirst(true);
      setNotice(text.tooLongAgo);
      return;
    }

    if (answer.body?.error === "wrong_password") {
      setPassword("");
    }

    said(answer.body?.error ?? "", answer.status, answer.body?.retryAfter, text.wrongApp);
  }

  async function open(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (!ticket) {
      void ask(second);
      return;
    }

    setPending(true);
    setProblem(null);

    const answer = await sendChange<{ unlocked?: boolean }>(state.adminPath, { path: "/api/admin/unlock/code", body: { ticket: ticket.ticket, code } });

    if (answer.ok) {
      onOpen();
      return;
    }

    setPending(false);

    if (answer.body?.error === "code_expired") {
      setTicket(null);
    }

    said(answer.body?.error ?? "", answer.status, answer.body?.retryAfter, text.wrongMail);
  }

  // Another mail needs the next code of the app, unless the sign in is still fresh enough
  function again() {
    setProblem(null);

    if (first) {
      setTicket(null);
      setNotice(text.nextCode);
    } else {
      void ask("");
    }
  }

  return (
    <form ref={form} className={login.form} onSubmit={(event) => void open(event)} aria-busy={pending}>
      <h1 className={login.title}>{ticket ? text.mailTitle : text.unlockTitle}</h1>
      <p className={login.hint}>
        {ticket ? text.mailSent.replace("{email}", () => email).replace("{minutes}", String(ticket.minutes)) : first ? text.unlockText : text.mailOnly.replace("{email}", () => email)}
      </p>

      {notice && (
        <p className={gate.notice} role="status">
          {notice}
        </p>
      )}

      {ticket ? (
        <label className={login.field}>
          <span>{words.code}</span>
          <MailCodeInput className={login.code} name="code" autoFocus value={code} onValue={setCode} />
        </label>
      ) : (
        first && (
          <>
            <label className={login.field}>
              <span>{text.password}</span>
              <span className={login.password}>
                <input
                  type={showPassword ? "text" : "password"}
                  name="password"
                  autoComplete="current-password"
                  required
                  autoFocus
                  maxLength={128}
                  placeholder={words.yourPassword}
                  value={password}
                  onChange={(event) => setPassword(event.target.value)}
                  onFocus={() => onTyping?.(!showPassword)}
                  onBlur={() => onTyping?.(false)}
                />
                <button type="button" aria-pressed={showPassword} onClick={() => setShowPassword((shown) => !shown)}>
                  {showPassword ? words.hide : words.show}
                </button>
              </span>
            </label>

            <div className={login.from}>
              <svg viewBox="0 0 24 24" width="30" height="30" fill="none" stroke="var(--brand)" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                <rect x="6" y="2.5" width="12" height="19" rx="3" />
                <path d="M10.5 18h3" />
              </svg>
              <p>
                {words.secondOpen}
                <small>{text.once}</small>
              </p>
              <CodeWindow label={words.secondLeft} />
            </div>

            <CodeBoxes value={second} label={words.secondDigits} disabled={false} focus={false} onChange={setSecond} onFull={(digits) => password && void ask(digits)} />
          </>
        )
      )}

      <p key={problem?.text} className={login.error} role="alert">
        {problem?.text}
      </p>

      <button className={`button ${login.submit}`} type="submit" disabled={pending}>
        {pending ? words.wait : ticket ? text.open : first ? text.next : text.sendCode}
      </button>
      <div className={login.links}>
        <button className={login.link} type="button" disabled={pending} onClick={leave.action}>
          {leave.label}
        </button>
        {ticket && (
          <button className={login.link} type="button" disabled={pending || left > 0} onClick={again}>
            {left > 0 ? text.againIn.replace("{seconds}", String(left)) : text.again}
          </button>
        )}
      </div>
    </form>
  );
}

/** Stands in place of every page of the admin side until this session gave the password, the app and the mail. */
export function UnlockScreen({ state }: { state: LockedState }) {
  const router = useRouter();
  const [hiding, setHiding] = useState(false);

  return (
    <div className={login.page}>
      <header className={login.header}>
        <Logo href="/dashboard" />
      </header>

      <main className={login.main}>
        <div className={login.wrap}>
          <Image className={`${login.guide} ${hiding ? login.ducked : ""}`} src="/characters/dragon.webp" width={720} height={900} alt={pictureAlt[state.language].dragon} priority />

          <div className={login.card}>
            <UnlockForm state={state} onOpen={() => router.refresh()} onTyping={setHiding} leave={{ label: dictionaries[state.language].admin.gate.toPanel, action: () => router.push("/dashboard") }} />
          </div>
        </div>
      </main>
    </div>
  );
}

/** The same over a page that was open for longer than the session may use the admin side, so nothing typed on it is lost. */
export function UnlockDialog({ state, onDone }: { state: LockedState; onDone: (opened: boolean) => void }) {
  const modal = useRef<HTMLDialogElement>(null);
  const opened = useRef(false);

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  return (
    <dialog ref={modal} className={gate.dialog} aria-label={dictionaries[state.language].admin.gate.unlockTitle} onClose={() => onDone(opened.current)}>
      <UnlockForm
        state={state}
        onOpen={() => {
          opened.current = true;
          modal.current?.close();
        }}
        leave={{ label: dictionaries[state.language].admin.gate.cancel, action: () => modal.current?.close() }}
      />
    </dialog>
  );
}
