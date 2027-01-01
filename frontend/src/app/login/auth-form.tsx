"use client";

import Image from "next/image";
import { useRouter, useSearchParams } from "next/navigation";
import { useEffect, useState, useSyncExternalStore, type FormEvent } from "react";

import { LegalLinks } from "@/components/legal/legal-links";


import { irisNavigate } from "@/components/motion/iris-navigate";
import { spendCode } from "@/lib/app-code";
import { cameFrom } from "@/lib/came-from";
import type { Dictionary } from "@/lib/i18n";
import { invitation, keptReturn, returnKey, safeReturn, takeReturn } from "@/lib/return-to";

import styles from "./login.module.css";
import { CodeBoxes, CodeWindow } from "./second-step";

type Mode = "signin" | "signup";
type Step = "form" | "code" | "forgot" | "reset" | "second"; // A sign in and a sign up wait for a code, a new password asks for the email first, an admin with an app gives its code

// What the auth routes answer, a step that mailed a code gives the ticket that goes with it
type Answer = { error?: string; code?: { ticket: string; email: string }; secondFactor?: { ticket: string } } | null;

function subscribeNever() {
  return () => {};
}

type AuthFormProps = { words: Dictionary["login"]; mascot: string; signUpOpen: boolean; preRegistration: boolean };

// The page stays alive behind the others, a new visit starts with an empty form and in the mode its link asks for
export function AuthForm(props: AuthFormProps) {
  return <Form key={useRouter().bfcacheId} {...props} />;
}

function Form({ words, mascot, signUpOpen, preRegistration }: AuthFormProps) {
  const searchParams = useSearchParams();
  const redirectError = searchParams.get("error");
  const secondFromGoogle = /^[0-9a-f]{64}$/.test(searchParams.get("second") ?? "") ? (searchParams.get("second") as string) : ""; // Google sends an account with an authenticator app back here
  const waitingFromGoogle = redirectError === "pre_registration_pending";

  // Who comes with the link of a game jam and its code gets in at once, a waitlist is not for them
  const kept = useSyncExternalStore(subscribeNever, keptReturn, () => null);
  const from = useSyncExternalStore(subscribeNever, cameFrom, () => ""); // The label of the link that led here, it goes along with a sign up
  const invited = invitation(safeReturn(searchParams.get("next")) ?? kept);
  const waitlist = preRegistration && !invited;

  const [mode, setMode] = useState<Mode>(signUpOpen && searchParams.get("mode") === "signup" ? "signup" : "signin");
  const [displayName, setDisplayName] = useState("");
  const [email, setEmail] = useState("");
  const [password, setPassword] = useState("");
  const [showPassword, setShowPassword] = useState(false);
  const [pending, setPending] = useState(false);
  const [typingPassword, setTypingPassword] = useState(false);
  const [error, setError] = useState<string | null>(
    redirectError && !waitingFromGoogle ? (words.errors[redirectError] ?? words.fallback) : null,
  );
  const [waitingFor, setWaitingFor] = useState<string | null>(null); // The email of a pre-registration that just went in
  const [step, setStep] = useState<Step>(secondFromGoogle ? "second" : "form");
  const [ticket, setTicket] = useState(secondFromGoogle);
  const [codeFor, setCodeFor] = useState(""); // The email the code went to
  const [code, setCode] = useState("");
  const [notice, setNotice] = useState<string | null>(null);
  const [accepted, setAccepted] = useState(false); // The box of the terms, a sign up can't go without it
  const [recovery, setRecovery] = useState(false); // The second step takes a recovery code instead of the code of the app

  // A program that sent its user to sign in gets them back after it, through Google too
  useEffect(() => {
    const next = safeReturn(searchParams.get("next"));

    if (next) {
      try {
        sessionStorage.setItem(returnKey, next);
      } catch {}
    }
  }, [searchParams]);

  // The ticket leaves the address bar once it is in the form
  useEffect(() => {
    if (secondFromGoogle) {
      window.history.replaceState(null, "", window.location.pathname);
    }
  }, [secondFromGoogle]);

  const signingUp = mode === "signup";
  const firstPath = signingUp ? "/api/auth/register" : "/api/auth/login";
  const googleQuery = new URLSearchParams({ ...invited, ...(from ? { from } : {}) }).toString();

  function changeMode(next: Mode) {
    setMode(next);
    setError(null);
  }

  function changeStep(next: Step) {
    setStep(next);
    setError(null);
    setNotice(null);
    setCode("");
    setRecovery(false);
  }

  // Send a step and go where its answer leads, the error stays on the card
  async function send(path: string, body: object, codeStep: Step = "code") {
    setPending(true);
    setError(null);
    setNotice(null);

    try {
      const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
      const answer = (await response.json().catch(() => null)) as Answer;

      if (answer?.secondFactor) {
        setTicket(answer.secondFactor.ticket);
        setStep("second");
        setCode("");
        setPending(false);
        return true;
      }

      if (answer?.code) {
        setTicket(answer.code.ticket);
        setCodeFor(answer.code.email);
        setStep(codeStep);
        setPending(false);
        return true;
      }

      // With pre-registration on a sign up only leaves a request, there is no session to go on with
      if (response.status === 202) {
        setWaitingFor(codeFor || email);
        setPassword("");
        changeStep("form");
        setPending(false);
        return true;
      }

      if (response.ok) {
        if (step === "second" && "code" in body) {
          spendCode(String(body.code));
        }

        irisNavigate(takeReturn() ?? "/dashboard");
        return true;
      }

      // The code of an app isn't in a mail, and a ticket that is gone means the password again
      const second: Record<string, string> = { wrong_code: words.secondWrong, code_expired: words.secondExpired };

      setError((answer?.error && ((step === "second" && second[answer.error]) || words.errors[answer.error])) || words.fallback);

      // Six boxes that still hold a wrong code would have to be emptied by hand first
      if (step === "second" && !recovery) {
        setCode("");
      }
    } catch {
      setError(words.offline);
    }

    setPending(false);
    return false;
  }

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setCode("");
    void send(firstPath, { email, password, displayName, ...(signingUp ? { acceptTerms: accepted, from } : {}) });
  }

  function submitCode(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (step === "second") {
      void send("/api/auth/login/second", { ticket, code }, "second");
    } else if (step === "reset") {
      void send("/api/auth/reset", { ticket, code, password }, "reset");
    } else {
      void send(`${firstPath}/code`, { ticket, code, ...(signingUp ? invited : null) });
    }
  }

  function submitForgot(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPassword("");
    void send("/api/auth/forgot", { email }, "reset");
  }

  // The first step again, a new code with a new ticket
  async function sendAgain() {
    const sent = step === "reset" ? await send("/api/auth/forgot", { email }, "reset") : await send(firstPath, { email, password, displayName, ...(signingUp ? { acceptTerms: accepted, from } : {}) });

    if (sent) {
      setCode("");
      setNotice(words.codeSentAgain);
    }
  }

  function passwordField(fresh: boolean) {
    return (
      <label className={styles.field}>
        <span>{words.password}</span>
        <span className={styles.password}>
          <input
            type={showPassword ? "text" : "password"}
            name="password"
            autoComplete={fresh ? "new-password" : "current-password"}
            required
            minLength={fresh ? 8 : undefined}
            maxLength={128}
            placeholder={fresh ? words.newPassword : words.yourPassword}
            value={password}
            onChange={(event) => setPassword(event.target.value)}
            onFocus={() => setTypingPassword(true)}
            onBlur={() => setTypingPassword(false)}
          />
          <button type="button" aria-pressed={showPassword} onClick={() => setShowPassword((shown) => !shown)}>
            {showPassword ? words.hide : words.show}
          </button>
        </span>
      </label>
    );
  }

  const errorLine = (
    <p key={error} className={styles.error} role="alert">
      {error}
    </p>
  );

  return (
    <div className={styles.wrap}>
      {/* The mascot ducks behind the card while a password is being typed */}
      <Image
        className={`${styles.guide} ${typingPassword && !showPassword ? styles.ducked : ""} ${pending ? styles.hopping : ""}`}
        src="/characters/dragon.webp"
        width={720}
        height={900}
        alt={mascot}
        priority
      />

      <div className={styles.card}>
      {waitingFor ? (
        <div className={styles.done} role="status">
          <span className={styles.doneMark} aria-hidden="true">
            <svg viewBox="0 0 24 24" width="26" height="26" fill="none" stroke="currentColor" strokeWidth="2.6" strokeLinecap="round" strokeLinejoin="round">
              <path d="m5 12.5 4.5 4.5L19 7.5" />
            </svg>
          </span>
          <h1 className={styles.title}>{words.preDoneTitle}</h1>
          <p>{words.preDoneText.replace("{email}", waitingFor)}</p>
          <button
            className={`button ${styles.submit}`}
            type="button"
            onClick={() => {
              setWaitingFor(null);
              changeMode("signin");
            }}
          >
            {words.preBack}
          </button>
        </div>
      ) : step === "forgot" ? (
        <form className={styles.form} onSubmit={submitForgot}>
          <h1 className={styles.title}>{words.forgotTitle}</h1>
          <p className={styles.hint}>{words.forgotText}</p>

          <label className={styles.field}>
            <span>{words.email}</span>
            <input type="email" name="email" autoComplete="email" required placeholder="you@studio.com" value={email} onChange={(event) => setEmail(event.target.value)} />
          </label>

          {errorLine}

          <button className={`button ${styles.submit}`} type="submit" disabled={pending}>
            {pending ? words.wait : words.forgotSend}
          </button>
          <button className={styles.link} type="button" onClick={() => changeStep("form")}>
            {words.back}
          </button>
        </form>
      ) : step === "second" ? (
        <form className={styles.form} onSubmit={submitCode}>
          <h1 className={styles.title}>{words.secondTitle}</h1>

          {/* Where the code comes from, and how long the one on the phone still works */}
          <div className={styles.from}>
            <svg viewBox="0 0 24 24" width="30" height="30" fill="none" stroke="var(--brand)" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
              {recovery ? (
                <>
                  <circle cx="8" cy="15" r="4.5" />
                  <path d="m11.5 11.5 8-8M16.5 6.5l2.5 2.5M14 9l2 2" />
                </>
              ) : (
                <>
                  <rect x="6" y="2.5" width="12" height="19" rx="3" />
                  <path d="M10.5 18h3" />
                </>
              )}
            </svg>
            <p>
              {recovery ? words.secondRecovery : words.secondOpen}
              <small>{recovery ? words.secondRecoveryText : words.secondApps}</small>
            </p>
            {!recovery && <CodeWindow label={words.secondLeft} />}
          </div>

          {recovery ? (
            <label className={styles.field}>
              <span>{words.secondRecovery}</span>
              <input
                className={styles.code}
                type="text"
                name="code"
                autoComplete="off"
                maxLength={24}
                required
                autoFocus
                placeholder="abcd-ef12-3456-7890"
                value={code}
                onChange={(event) => setCode(event.target.value)}
              />
            </label>
          ) : (
            <CodeBoxes value={code} label={words.secondDigits} disabled={pending} onChange={setCode} onFull={(full) => void send("/api/auth/login/second", { ticket, code: full }, "second")} />
          )}

          {errorLine}

          <button className={`button ${styles.submit}`} type="submit" disabled={pending}>
            {pending ? words.wait : words.signIn}
          </button>
          <div className={styles.links}>
            <button className={styles.link} type="button" onClick={() => changeStep("form")}>
              {words.back}
            </button>
            <button
              className={styles.link}
              type="button"
              onClick={() => {
                setRecovery((on) => !on);
                setCode("");
                setError(null);
              }}
            >
              {recovery ? words.secondUseApp : words.secondUseRecovery}
            </button>
          </div>
        </form>
      ) : step === "code" || step === "reset" ? (
        <form className={styles.form} onSubmit={submitCode}>
          <h1 className={styles.title}>{step === "reset" ? words.forgotTitle : words.codeTitle}</h1>
          <p className={styles.hint}>{(step === "reset" ? words.resetText : words.codeText).replace("{email}", codeFor)}</p>

          {notice && (
            <p className={styles.notice} role="status">
              {notice}
            </p>
          )}

          <label className={styles.field}>
            <span>{words.code}</span>
            <input
              className={styles.code}
              type="text"
              name="code"
              autoComplete="one-time-code"
              autoCapitalize="characters"
              spellCheck={false}
              pattern="[0-9A-Za-z \-]{8,10}"
              maxLength={10}
              required
              autoFocus
              placeholder="K7QM 4TXP"
              value={code}
              onChange={(event) => setCode(event.target.value)}
            />
          </label>

          {step === "reset" && passwordField(true)}

          {errorLine}

          <button className={`button ${styles.submit}`} type="submit" disabled={pending}>
            {pending ? words.wait : step === "reset" ? words.resetSend : words.codeSend}
          </button>
          <div className={styles.links}>
            <button className={styles.link} type="button" disabled={pending} onClick={() => void sendAgain()}>
              {words.codeAgain}
            </button>
            <button className={styles.link} type="button" onClick={() => changeStep(step === "reset" ? "forgot" : "form")}>
              {words.back}
            </button>
          </div>
        </form>
      ) : (
      <>
      <h1 className={styles.title}>{signingUp ? (waitlist ? words.preTitle : words.joinTitle) : words.backTitle}</h1>

      {waitingFromGoogle && (
        <p className={styles.notice} role="status">
          {words.errors.pre_registration_pending}
        </p>
      )}

      <div className={styles.tabs} data-mode={mode} role="group" aria-label={words.tabs}>
        <button type="button" aria-pressed={!signingUp} onClick={() => changeMode("signin")}>
          {words.signIn}
        </button>
        <button type="button" aria-pressed={signingUp} disabled={!signUpOpen} title={signUpOpen ? undefined : words.closedSignUp} onClick={() => changeMode("signup")}>
          {waitlist ? words.preRegister : words.create}
        </button>
      </div>

      {/* The backend answers with a redirect to Google, so the browser has to leave this page */}
      <a className={styles.google} href={`/api/auth/google${googleQuery ? `?${googleQuery}` : ""}`}>
        <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true">
          <path fill="#4285F4" d="M22.56 12.25c0-.78-.07-1.53-.2-2.25H12v4.26h5.92a5.06 5.06 0 0 1-2.2 3.32v2.77h3.57c2.08-1.92 3.27-4.74 3.27-8.1Z" />
          <path fill="#34A853" d="M12 23c2.97 0 5.46-.98 7.28-2.65l-3.57-2.77c-.98.66-2.24 1.06-3.71 1.06-2.86 0-5.28-1.93-6.15-4.53H2.18v2.84A11 11 0 0 0 12 23Z" />
          <path fill="#FBBC05" d="M5.85 14.11a6.6 6.6 0 0 1 0-4.22V7.05H2.18a11 11 0 0 0 0 9.9l3.67-2.84Z" />
          <path fill="#EA4335" d="M12 5.38c1.62 0 3.06.56 4.2 1.64l3.15-3.15A10.97 10.97 0 0 0 12 1 11 11 0 0 0 2.18 7.05l3.67 2.84C6.72 7.31 9.14 5.38 12 5.38Z" />
        </svg>
        {words.google}
      </a>
      <p className={styles.terms}>
        <LegalLinks text={words.googleTerms} names={words.legalNames} />
      </p>

      <p className={styles.divider}>
        <span>{words.or}</span>
      </p>

      <form className={styles.form} onSubmit={submit}>
        {signingUp && waitlist && <p className={styles.hint}>{words.preHint}</p>}

        <div className={styles.collapse} data-open={signingUp}>
          <label className={styles.field}>
            <span>{words.name}</span>
            <input
              type="text"
              name="name"
              autoComplete="name"
              maxLength={80}
              tabIndex={signingUp ? 0 : -1}
              placeholder={words.namePlaceholder}
              value={displayName}
              onChange={(event) => setDisplayName(event.target.value)}
            />
          </label>
        </div>

        <label className={styles.field}>
          <span>{signingUp ? words.email : words.emailOrName}</span>
          <input
            type={signingUp ? "email" : "text"}
            name="email"
            autoComplete={signingUp ? "email" : "username"}
            required
            placeholder="you@studio.com"
            value={email}
            onChange={(event) => setEmail(event.target.value)}
          />
        </label>

        {passwordField(signingUp)}

        {!signingUp && (
          <button className={`${styles.link} ${styles.forgot}`} type="button" onClick={() => changeStep("forgot")}>
            {words.forgot}
          </button>
        )}

        {signingUp && (
          <label className={styles.accept}>
            <input type="checkbox" required checked={accepted} onChange={(event) => setAccepted(event.target.checked)} />
            <span>
              <LegalLinks text={words.acceptTerms} names={words.legalNames} />
            </span>
          </label>
        )}

        {errorLine}

        <button className={`button ${styles.submit}`} type="submit" disabled={pending}>
          {pending ? words.wait : signingUp ? (waitlist ? words.preSend : words.create) : words.signIn}
        </button>
      </form>
      </>
      )}
      </div>
    </div>
  );
}
