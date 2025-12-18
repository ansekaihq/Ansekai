"use client";

import Image from "next/image";
import { useSearchParams } from "next/navigation";
import { useState, type FormEvent } from "react";


import { irisNavigate } from "@/components/motion/iris-navigate";
import type { Dictionary } from "@/lib/i18n";

import styles from "./login.module.css";

type Mode = "signin" | "signup";

export function AuthForm({ words, signUpOpen, preRegistration }: { words: Dictionary["login"]; signUpOpen: boolean; preRegistration: boolean }) {
  const redirectError = useSearchParams().get("error");
  const waitingFromGoogle = redirectError === "pre_registration_pending";

  const [mode, setMode] = useState<Mode>("signin");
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

  const signingUp = mode === "signup";

  function changeMode(next: Mode) {
    setMode(next);
    setError(null);
  }

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch(signingUp ? "/api/auth/register" : "/api/auth/login", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ email, password, displayName }),
      });

      // With pre-registration on a sign up only leaves a request, there is no session to go on with
      if (response.status === 202) {
        setWaitingFor(email);
        setPassword("");
        setPending(false);
        return;
      }

      if (response.ok) {
        irisNavigate("/dashboard");
        return;
      }

      const body = (await response.json().catch(() => null)) as { error?: string } | null;
      setError((body?.error && words.errors[body.error]) || words.fallback);
    } catch {
      setError(words.offline);
    }

    setPending(false);
  }

  return (
    <div className={styles.wrap}>
      {/* The engineer ducks behind the card while a password is being typed */}
      <Image
        className={`${styles.guide} ${typingPassword && !showPassword ? styles.ducked : ""} ${pending ? styles.hopping : ""}`}
        src="/characters/login.webp"
        width={745}
        height={900}
        alt=""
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
      ) : (
      <>
      <h1 className={styles.title}>{signingUp ? (preRegistration ? words.preTitle : words.joinTitle) : words.backTitle}</h1>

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
          {preRegistration ? words.preRegister : words.create}
        </button>
      </div>

      {/* The backend answers with a redirect to Google, so the browser has to leave this page */}
      {/* eslint-disable-next-line @next/next/no-html-link-for-pages */}
      <a className={styles.google} href="/api/auth/google">
        <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true">
          <path fill="#4285F4" d="M22.56 12.25c0-.78-.07-1.53-.2-2.25H12v4.26h5.92a5.06 5.06 0 0 1-2.2 3.32v2.77h3.57c2.08-1.92 3.27-4.74 3.27-8.1Z" />
          <path fill="#34A853" d="M12 23c2.97 0 5.46-.98 7.28-2.65l-3.57-2.77c-.98.66-2.24 1.06-3.71 1.06-2.86 0-5.28-1.93-6.15-4.53H2.18v2.84A11 11 0 0 0 12 23Z" />
          <path fill="#FBBC05" d="M5.85 14.11a6.6 6.6 0 0 1 0-4.22V7.05H2.18a11 11 0 0 0 0 9.9l3.67-2.84Z" />
          <path fill="#EA4335" d="M12 5.38c1.62 0 3.06.56 4.2 1.64l3.15-3.15A10.97 10.97 0 0 0 12 1 11 11 0 0 0 2.18 7.05l3.67 2.84C6.72 7.31 9.14 5.38 12 5.38Z" />
        </svg>
        {words.google}
      </a>

      <p className={styles.divider}>
        <span>{words.or}</span>
      </p>

      <form className={styles.form} onSubmit={submit}>
        {signingUp && preRegistration && <p className={styles.hint}>{words.preHint}</p>}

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

        <label className={styles.field}>
          <span>{words.password}</span>
          <span className={styles.password}>
            <input
              type={showPassword ? "text" : "password"}
              name="password"
              autoComplete={signingUp ? "new-password" : "current-password"}
              required
              minLength={signingUp ? 8 : undefined}
              maxLength={128}
              placeholder={signingUp ? words.newPassword : words.yourPassword}
              value={password}
              onChange={(event) => setPassword(event.target.value)}
              onFocus={() => setTypingPassword(true)}
              onBlur={() => setTypingPassword(false)}
            />
            <button
              type="button"
              aria-pressed={showPassword}
              onClick={() => setShowPassword((shown) => !shown)}
            >
              {showPassword ? words.hide : words.show}
            </button>
          </span>
        </label>

        <p key={error} className={styles.error} role="alert">
          {error}
        </p>

        <button className={`button ${styles.submit}`} type="submit" disabled={pending}>
          {pending ? words.wait : signingUp ? (preRegistration ? words.preSend : words.create) : words.signIn}
        </button>
      </form>
      </>
      )}
      </div>
    </div>
  );
}
