"use client";

import Link from "next/link";
import { useEffect, useEffectEvent, useId, useRef, useState, type FormEvent } from "react";

import { isJamCode, jamScreen, type Jam, type Jams } from "@/lib/jams";

import { ask, problemText, type Problem } from "./ask";
import styles from "./jam-join.module.css";
import { keepCode, plainCode, takeCode } from "./kept-code";

// How somebody came to a jam: with the code of a mail, or back from itch.io with what happened there
export type Arrival = { code: string; itch: string | null };

type JamJoinProps = {
  jam: Jam;
  itch: Jams["itch"];
  arrival: Arrival | null;
  holds: boolean; // The itch.io account holds a place in a jam that runs, it can't be changed until that is over
  onJoined: (joined: NonNullable<Jam["joined"]>) => void;
  onItch: (itch: Jams["itch"]) => void;
};

// The way into one jam: the itch.io account first when the jam is there, then one button. It tries without a code as long as nobody typed one
export function JamJoin({ jam, itch, arrival, holds, onJoined, onItch }: JamJoinProps) {
  const needsItch = jam.itch && itch.username === null;
  const back = arrival?.itch === "done" && jam.itch && !needsItch; // Fresh from itch.io, the join they left for goes on by itself

  const [code, setCode] = useState(arrival?.code ?? "");
  const [asksCode, setAsksCode] = useState(!jam.byGame || code !== "");
  const [pending, setPending] = useState<"join" | "unlink" | null>(back ? "join" : null);
  const [problem, setProblem] = useState<Problem | null>(arrival?.itch && arrival.itch !== "done" ? { error: arrival.itch, retryAfter: 0 } : null);
  const [ways, setWays] = useState(false); // Joining without a code found no game, so both ways in are explained
  const [unlinked, setUnlinked] = useState(false);
  const [refused, setRefused] = useState(0); // Counts the answers to a press of Join that let nobody in

  const field = useRef<HTMLInputElement>(null);
  const button = useRef<HTMLButtonElement>(null);
  const start = useRef<HTMLAnchorElement>(null);
  const tried = useRef(false);
  const errorId = useId();

  async function join(typed: string) {
    const sent = typed.trim();
    const answer = await ask("/api/jams/join", sent ? { slug: jam.slug, code: sent } : { slug: jam.slug });

    if (answer.joined) {
      onJoined(answer.joined);
      return;
    }

    const failed = answer.problem ?? { error: "", retryAfter: 0 };

    setPending(null);
    setProblem(failed);
    setCode(typed);

    if (failed.error === "no_game") {
      setWays(true);
    }

    if (sent || failed.error === "no_game" || failed.error === "itch_unreachable") {
      setAsksCode(true);
    }

    // The account was unlinked somewhere else meanwhile
    if (failed.error === "itch_needed") {
      onItch({ ...itch, username: null, url: null });
    }
  }

  const goOn = useEffectEvent(() => {
    const kept = takeCode(jam.slug) || code;

    // Only a code opens this one, so it waits for somebody to type it
    if (!kept && !jam.byGame) {
      setPending(null);
      return;
    }

    void join(kept);
  });

  // Once for each way over itch.io, whether a code waited here or not
  useEffect(() => {
    if (back && !tried.current) {
      tried.current = true;
      goOn();
    }
  }, [back]);

  // A button that waits loses the focus, it comes back with the answer. A wrong code is what has to change
  const focusAgain = useEffectEvent(() => (problem?.error === "wrong_code" ? field : button).current?.focus());

  useEffect(() => {
    if (refused > 0) {
      focusAgain();
    }
  }, [refused]);

  useEffect(() => {
    if (unlinked) {
      start.current?.focus();
    }
  }, [unlinked]);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending("join");
    setProblem(null);
    await join(code);
    setRefused((count) => count + 1);
  }

  async function unlink() {
    setPending("unlink");
    setProblem(null);

    const { problem: failed } = await ask("/api/itch/unlink", {});

    setPending(null);

    if (failed) {
      setProblem(failed);
      return;
    }

    onItch({ ...itch, username: null, url: null });
    setWays(false);
    setUnlinked(true);
  }

  const error = problem && (
    <p id={errorId} className={styles.error} role="alert">
      {problemText(problem)}{" "}
      {problem.error === "not_signed_in" && <Link href={`/login?next=${encodeURIComponent(jamScreen(jam.slug, isJamCode(plainCode(code)) ? plainCode(code) : ""))}`}>Sign in again</Link>}
    </p>
  );

  if (needsItch) {
    return (
      <div className={styles.join}>
        <h3>Join with itch.io</h3>
        {itch.ready ? (
          <>
            <p>This jam is on itch.io. Sign in there once, so we know which account is yours. We learn the number, name and page of your account there, and nothing is posted.</p>
            {unlinked && <p>itch.io takes the account you are signed in to over there. Sign out of it first to use another one.</p>}
            {error}
            {/* The backend answers with a redirect to itch.io, so the browser has to leave this page */}
            <a ref={start} className={`button ${styles.go}`} href={`/api/itch/start?jam=${jam.slug}`} onClick={() => code && keepCode(jam.slug, code)}>
              Continue with itch.io
            </a>
            {code && <small>The code from your link is kept until you are back.</small>}
          </>
        ) : (
          <p>This jam is on itch.io, and signing in with itch.io isn&apos;t set up on this server yet. Try again later.</p>
        )}
      </div>
    );
  }

  return (
    <form className={styles.join} onSubmit={submit} aria-busy={pending !== null}>
      <h3>Join the jam</h3>

      {jam.itch ? (
        <div className={styles.account}>
          <p>
            Signed in to itch.io as <b>{itch.username}</b>
          </p>
          {!holds && (
            <button type="button" className={styles.link} disabled={pending !== null} onClick={() => void unlink()}>
              {pending === "unlink" ? "One moment..." : "Use another account"}
            </button>
          )}
        </div>
      ) : null}

      {!jam.byGame && <p>Type the code of the jam. The host mails it to everybody who joined.</p>}

      {ways && (
        <div className={styles.ways}>
          {problem?.error === "no_game" && error}
          <p>There are two ways in:</p>
          <ul>
            <li>
              <b>With the code.</b> The host mails it to everybody who joined the jam. Type it below.
            </li>
            <li>
              <b>With your game.</b> Send it to{" "}
              {jam.page ? (
                <a href={jam.page} target="_blank" rel="noreferrer">
                  the jam on itch.io
                </a>
              ) : (
                "the jam on itch.io"
              )}{" "}
              and press Join again. An early build counts, you can change it until the end.
            </li>
          </ul>
        </div>
      )}

      {problem?.error !== "no_game" && error}

      <div className={styles.row}>
        {asksCode && (
          <label className={styles.field}>
            <span>Code of the jam</span>
            <input
              ref={field}
              type="text"
              name="code"
              autoComplete="off"
              autoCapitalize="characters"
              spellCheck={false}
              maxLength={60}
              required={!jam.byGame}
              aria-invalid={problem?.error === "wrong_code"}
              aria-describedby={problem?.error === "wrong_code" ? errorId : undefined}
              value={code}
              onChange={(event) => setCode(event.target.value)}
            />
          </label>
        )}

        <button ref={button} className={`button ${styles.go}`} type="submit" disabled={pending !== null}>
          {pending === "join" ? "Joining..." : "Join"}
        </button>

        {!asksCode && (
          <button type="button" className={styles.link} disabled={pending !== null} onClick={() => setAsksCode(true)}>
            I have a code
          </button>
        )}
      </div>
    </form>
  );
}
