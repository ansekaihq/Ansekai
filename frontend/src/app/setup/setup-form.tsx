"use client";

import Image from "next/image";
import Link from "next/link";
import { useState, type FormEvent } from "react";

import { Arrow } from "@/components/ui/arrow";
import { SwitchRow } from "@/components/ui/switch";
import { dictionaries, languages, type Language } from "@/lib/i18n";
import { pictureAlt } from "@/lib/site-data";

import login from "../login/login.module.css";
import styles from "./setup.module.css";

type Access = "local" | "public";

type Role = "main" | "node";

// Welcome, then one question at a time, the answers only reach the server at the end
// A main asks for its admin and its site, a node only for the network it joins
const flows = {
  main: ["welcome", "language", "role", "games", "admin", "access", "verify", "done"],
  node: ["welcome", "language", "role", "games", "node", "done"],
} as const;

type Step = (typeof flows)[Role][number];

const welcome = "Welcome";

// needsToken: install.sh gave this server a setup code, whoever installed it shows it once
export function SetupForm({ needsToken }: { needsToken: boolean }) {
  const [step, setStep] = useState<Step>("welcome");
  const [language, setLanguage] = useState<Language>("en");
  const [role, setRole] = useState<Role>("main");
  const [token, setToken] = useState("");
  const [joinCode, setJoinCode] = useState("");
  const [name, setName] = useState("");
  const [region, setRegion] = useState("");
  const [takesGames, setTakesGames] = useState(true);
  const [gamesAnyway, setGamesAnyway] = useState(false); // The main didn't take a no
  const [members, setMembers] = useState<{ name: string; role: string }[]>([]);
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [again, setAgain] = useState("");
  const [email, setEmail] = useState("");
  const [ticket, setTicket] = useState("");
  const [code, setCode] = useState("");
  const [access, setAccess] = useState<Access>("local");
  const [landing, setLanding] = useState(false);
  const [landingTouched, setLandingTouched] = useState(false);
  const [unlimited, setUnlimited] = useState(false);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [adminPath, setAdminPath] = useState<string | null>(null);
  const [copied, setCopied] = useState(false);
  const words = dictionaries[language].setup;
  const flow: readonly Step[] = flows[role];
  const position = flow.indexOf(step);
  const questions = flow.length - 2;

  function go(next: Step) {
    setError(null);
    setStep(next);
  }

  // The landing page follows the access until someone sets it by hand
  function chooseAccess(next: Access) {
    setAccess(next);

    if (!landingTouched) {
      setLanding(next === "public");
    }
  }

  function checkAdmin(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (password !== again) {
      setError(words.mismatch);
      return;
    }

    go("access");
  }

  async function finish(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/setup", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ token: token.trim(), username, password, email, language, public: access === "public", landing, unlimited, region, takesGames }),
      });
      const body = (await response.json().catch(() => null)) as { user?: { adminPath?: string }; code?: { ticket: string }; error?: string } | null;

      if (response.ok && body?.user?.adminPath) {
        setAdminPath(body.user.adminPath);

        // The email is kept once its code comes back, a code that couldn't go out leaves it for the admin side
        if (body.code?.ticket) {
          setTicket(body.code.ticket);
          go("verify");
        } else {
          go("done");
        }
      } else {
        // A name, password or email the server refused sends the admin back to that step
        if (body?.error === "invalid_username" || body?.error === "username_taken" || body?.error === "invalid_password" || body?.error === "invalid_email") {
          setStep("admin");
        }

        if (body?.error === "invalid_region" || body?.error === "wrong_setup_token") {
          setStep(body.error === "invalid_region" ? "games" : "role");
        }

        setError((body?.error && words.errors[body.error]) || words.failed);
      }
    } catch {
      setError(words.failed);
    }

    setPending(false);
  }

  // The admin is signed in after the setup, the code only proves the email
  async function verify(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/account/email/code", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ ticket, code }),
      });
      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      if (response.ok) {
        go("done");
      } else {
        setError((body?.error && words.errors[body.error]) || words.failed);
      }
    } catch {
      setError(words.failed);
    }

    setPending(false);
  }

  async function resend() {
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/account/email", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ email, password }) });
      const body = (await response.json().catch(() => null)) as { code?: { ticket: string }; error?: string } | null;

      if (response.ok && body?.code?.ticket) {
        setTicket(body.code.ticket);
        setCode("");
      } else {
        setError((body?.error && words.errors[body.error]) || words.failed);
      }
    } catch {
      setError(words.failed);
    }

    setPending(false);
  }

  async function join(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setError(null);

    try {
      const response = await fetch("/api/setup", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ token: token.trim(), role: "node", code: joinCode.trim(), name, language, region, takesGames }),
      });
      const body = (await response.json().catch(() => null)) as { members?: { name: string; role: string }[]; takesGames?: boolean; error?: string } | null;

      if (response.ok && body?.members) {
        setMembers(body.members);
        setGamesAnyway(!takesGames && body.takesGames !== false);
        go("done");
      } else {
        if (body?.error === "invalid_region" || body?.error === "wrong_setup_token") {
          setStep(body.error === "invalid_region" ? "games" : "role");
        }

        setError((body?.error && words.errors[body.error]) || words.failed);
      }
    } catch {
      setError(words.failed);
    }

    setPending(false);
  }

  const address = adminPath ? `${typeof window === "undefined" ? "" : window.location.origin}/${adminPath}` : "";

  return (
    <div className={`${login.wrap} ${styles.wrap}`}>
      <Image className={login.guide} src="/characters/dragon.webp" width={720} height={900} alt={pictureAlt[language].dragon} priority />

      <div className={`${login.card} ${styles.card}`}>
        {step !== "welcome" && step !== "done" && (
          <ol className={styles.progress} aria-label={`${position} / ${questions}`}>
            {Array.from({ length: questions }, (_, index) => index + 1).map((index) => (
              <li key={index} className={index <= position ? styles.reached : ""} />
            ))}
          </ol>
        )}

        <div key={step} className={styles.step}>
          {step === "welcome" && (
            <div className={styles.welcome}>
              <h1 className={styles.hello} aria-label={welcome}>
                {[...welcome].map((letter, index) => (
                  <span key={index} style={{ animationDelay: `${index * 70}ms` }} aria-hidden="true">
                    {letter}
                  </span>
                ))}
              </h1>
              <p className={styles.later}>Ansekai · Hoş geldin</p>
              <button className={`button ${styles.later} ${styles.start}`} type="button" aria-label={words.next} onClick={() => go("language")}>
                <Arrow to="right" />
              </button>
            </div>
          )}

          {step === "language" && (
            <>
              <h1 className={login.title}>{words.language}</h1>

              <div className={styles.choices} role="radiogroup" aria-label={words.language}>
                {languages.map((item) => (
                  <button key={item.id} type="button" role="radio" aria-checked={language === item.id} onClick={() => setLanguage(item.id)}>
                    <span className={styles.flag}>{item.id.toUpperCase()}</span>
                    <b>{item.label}</b>
                  </button>
                ))}
              </div>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} onClick={() => go("welcome")}>
                  <Arrow />
                </button>
                <button className="button" type="button" onClick={() => go("role")}>
                  {words.next}
                </button>
              </div>
            </>
          )}

          {step === "role" && (
            <form
              className={styles.form}
              onSubmit={(event) => {
                event.preventDefault();
                go("games");
              }}
            >
              <h1 className={login.title}>{words.role}</h1>

              <div className={styles.choices} role="radiogroup" aria-label={words.role}>
                {(["main", "node"] as const).map((item) => (
                  <button key={item} type="button" role="radio" aria-checked={role === item} onClick={() => setRole(item)}>
                    <b>{item === "main" ? words.main : words.node}</b>
                    <small>{item === "main" ? words.mainText : words.nodeText}</small>
                  </button>
                ))}
              </div>

              {needsToken && (
                <label className={login.field}>
                  <span>{words.setupToken}</span>
                  <input className={styles.mono} type="text" name="token" autoComplete="off" spellCheck={false} required value={token} onChange={(event) => setToken(event.target.value)} />
                  <small className={styles.hint}>{words.setupTokenHint}</small>
                </label>
              )}

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} onClick={() => go("language")}>
                  <Arrow />
                </button>
                <button className="button" type="submit">
                  {words.next}
                </button>
              </div>
            </form>
          )}

          {step === "games" && (
            <form
              className={styles.form}
              onSubmit={(event) => {
                event.preventDefault();
                go(role === "main" ? "admin" : "node");
              }}
            >
              <h1 className={login.title}>{words.games}</h1>

              <div className={`${styles.choices} ${styles.stacked}`} role="radiogroup" aria-label={words.games}>
                {[true, false].map((item) => (
                  <button key={String(item)} type="button" role="radio" aria-checked={takesGames === item} onClick={() => setTakesGames(item)}>
                    <b>{item ? words.gamesYes : words.gamesNo}</b>
                    <small>{item ? words.gamesYesText : role === "main" ? words.gamesNoMain : words.gamesNoNode}</small>
                  </button>
                ))}
              </div>

              <label className={login.field}>
                <span>{words.region}</span>
                <input type="text" name="region" autoComplete="off" required maxLength={40} placeholder="Europe" value={region} onChange={(event) => setRegion(event.target.value)} />
                <small className={styles.hint}>{words.regionHint}</small>
              </label>

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} onClick={() => go("role")}>
                  <Arrow />
                </button>
                <button className="button" type="submit">
                  {words.next}
                </button>
              </div>
            </form>
          )}

          {step === "node" && (
            <form className={styles.form} onSubmit={join}>
              <h1 className={login.title}>{words.join}</h1>
              <p className={styles.text}>{words.joinText}</p>

              <label className={login.field}>
                <span>{words.joinCode}</span>
                <input
                  className={styles.mono}
                  type="text"
                  name="code"
                  autoComplete="off"
                  spellCheck={false}
                  autoFocus
                  required
                  placeholder="ansekai-join:…"
                  value={joinCode}
                  onChange={(event) => setJoinCode(event.target.value)}
                />
              </label>

              <label className={login.field}>
                <span>{words.nodeName}</span>
                <input type="text" name="name" autoComplete="off" spellCheck={false} required placeholder="eu-1.example.com" value={name} onChange={(event) => setName(event.target.value)} />
                <small className={styles.hint}>{words.nodeNameHint}</small>
              </label>

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} disabled={pending} onClick={() => go("games")}>
                  <Arrow />
                </button>
                <button className="button" type="submit" disabled={pending}>
                  {pending ? words.joining : words.joinButton}
                </button>
              </div>
            </form>
          )}

          {step === "admin" && (
            <form className={styles.form} onSubmit={checkAdmin}>
              <h1 className={login.title}>{words.admin}</h1>
              <p className={styles.text}>{words.adminText}</p>

              <label className={login.field}>
                <span>{words.username}</span>
                <input
                  type="text"
                  name="username"
                  autoComplete="username"
                  autoFocus
                  required
                  minLength={3}
                  maxLength={32}
                  pattern="[A-Za-z0-9_.\-]+"
                  title={words.usernameHint}
                  value={username}
                  onChange={(event) => setUsername(event.target.value)}
                />
              </label>

              <label className={login.field}>
                <span>{words.email}</span>
                <input type="email" name="email" autoComplete="email" required maxLength={254} title={words.emailHint} value={email} onChange={(event) => setEmail(event.target.value)} />
              </label>

              <label className={login.field}>
                <span>{words.password}</span>
                <input type="password" name="password" autoComplete="new-password" required minLength={8} maxLength={128} value={password} onChange={(event) => setPassword(event.target.value)} />
              </label>

              <label className={login.field}>
                <span>{words.passwordAgain}</span>
                <input type="password" name="again" autoComplete="new-password" required minLength={8} maxLength={128} value={again} onChange={(event) => setAgain(event.target.value)} />
              </label>

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} onClick={() => go("games")}>
                  <Arrow />
                </button>
                <button className="button" type="submit">
                  {words.next}
                </button>
              </div>
            </form>
          )}

          {step === "access" && (
            <form className={styles.form} onSubmit={finish}>
              <h1 className={login.title}>{words.access}</h1>

              <div className={styles.choices} role="radiogroup" aria-label={words.access}>
                {(["local", "public"] as const).map((item) => (
                  <button key={item} type="button" role="radio" aria-checked={access === item} onClick={() => chooseAccess(item)}>
                    <b>{item === "local" ? words.local : words.public}</b>
                    <small>{item === "local" ? words.localText : words.publicText}</small>
                  </button>
                ))}
              </div>

              <SwitchRow
                label={words.landing}
                text={words.landingText}
                checked={landing}
                onChange={(checked) => {
                  setLanding(checked);
                  setLandingTouched(true);
                }}
              />

              <SwitchRow label={words.unlimited} text={words.unlimitedText} checked={unlimited} onChange={setUnlimited} />

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" aria-label={words.back} disabled={pending} onClick={() => go("admin")}>
                  <Arrow />
                </button>
                <button className="button" type="submit" disabled={pending}>
                  {pending ? words.wait : words.finish}
                </button>
              </div>
            </form>
          )}

          {step === "verify" && (
            <form className={styles.form} onSubmit={verify}>
              <h1 className={login.title}>{words.verify}</h1>
              <p className={styles.text}>{words.verifyText.replace("{email}", email)}</p>

              <label className={login.field}>
                <span>{words.code}</span>
                <input
                  type="text"
                  name="code"
                  autoComplete="one-time-code"
                  autoCapitalize="characters"
                  spellCheck={false}
                  autoFocus
                  required
                  pattern="[0-9A-Za-z \-]{8,10}"
                  maxLength={10}
                  value={code}
                  onChange={(event) => setCode(event.target.value)}
                />
              </label>

              <p key={error} className={login.error} role="alert">
                {error}
              </p>

              <div className={styles.nav}>
                <button className={styles.quiet} type="button" disabled={pending} onClick={() => void resend()}>
                  {words.resend}
                </button>
                <button className={styles.quiet} type="button" disabled={pending} onClick={() => go("done")}>
                  {words.later}
                </button>
                <button className="button" type="submit" disabled={pending}>
                  {pending ? words.verifying : words.verifyButton}
                </button>
              </div>
            </form>
          )}

          {step === "done" && role === "node" && (
            <>
              <h1 className={login.title}>{words.joinedTitle}</h1>
              <p className={styles.text}>{words.joinedText}</p>
              {gamesAnyway && (
                <p className={styles.care} role="status">
                  {words.gamesAnyway}
                </p>
              )}

              <b>{words.members}</b>
              <ul className={styles.members}>
                {members.map((member) => (
                  <li key={member.name}>
                    <code>{member.name}</code>
                    <small>{member.role === "main" ? words.main : words.node}</small>
                  </li>
                ))}
              </ul>
            </>
          )}

          {step === "done" && role === "main" && (
            <>
              <h1 className={login.title}>{words.doneTitle}</h1>
              <p className={styles.text}>{words.doneText}</p>

              <div className={styles.address}>
                <code>{address}</code>
                <button
                  type="button"
                  onClick={() => {
                    void navigator.clipboard.writeText(address).then(() => setCopied(true));
                  }}
                >
                  {copied ? words.copied : words.copy}
                </button>
              </div>

              <div className={styles.nav}>
                <Link className={styles.quiet} href="/dashboard">
                  {words.openPanel}
                </Link>
                <Link className="button" href={`/${adminPath}`}>
                  {words.openAdmin}
                </Link>
              </div>
            </>
          )}
        </div>
      </div>
    </div>
  );
}
