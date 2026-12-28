"use client";

import Link from "next/link";
import { useEffect, useEffectEvent, useId, useRef, useState, type FormEvent } from "react";

import { isJamCode, jamScreen, plainCode, type Jam } from "@/lib/jams";

import { ask, problemText, type Problem } from "./ask";
import styles from "./jam-join.module.css";

type JamJoinProps = {
  jam: Jam;
  arrived: string; // The code of the link they came with, or nothing
  onJoined: (joined: NonNullable<Jam["joined"]>) => void;
};

// The way into one jam: its code, which a link brings along, and one button
export function JamJoin({ jam, arrived, onJoined }: JamJoinProps) {
  const [code, setCode] = useState(arrived);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<Problem | null>(null);
  const [refused, setRefused] = useState(0); // Counts the answers to a press of Join that let nobody in

  const field = useRef<HTMLInputElement>(null);
  const button = useRef<HTMLButtonElement>(null);
  const errorId = useId();
  const wrong = problem?.error === "wrong_code";
  const old = wrong && code === arrived; // A new code ends the links that are out

  // A button that waits loses the focus, it comes back with the answer. A wrong code is what has to change
  const focusAgain = useEffectEvent(() => (wrong ? field : button).current?.focus());

  useEffect(() => {
    if (refused > 0) {
      focusAgain();
    }
  }, [refused]);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    const answer = await ask("/api/jams/join", { slug: jam.slug, code: code.trim() });

    if (answer.joined) {
      onJoined(answer.joined);
      return;
    }

    setPending(false);
    setProblem(answer.problem ?? { error: "", retryAfter: 0 });
    setRefused((count) => count + 1);
  }

  return (
    <form className={styles.join} onSubmit={submit} aria-busy={pending}>
      <h3>Join the jam</h3>
      {!problem && (
        <p>
          {arrived && code === arrived
            ? "Your link brought the code along, press Join and you are in."
            : "Type the code of the jam. It is in the link you find on the page of the jam or get from its host."}
        </p>
      )}

      {problem && (
        <p id={errorId} className={styles.error} role="alert">
          {old ? (
            <>
              Your link is an old one, its code doesn&apos;t open the jam any more. The new link is on {jam.page ? <a href={jam.page}>the page of the jam</a> : "the page of the jam"}, or its host has it.
            </>
          ) : (
            problemText(problem)
          )}{" "}
          {problem.error === "not_signed_in" && <Link href={`/login?next=${encodeURIComponent(jamScreen(jam.slug, isJamCode(plainCode(code)) ? plainCode(code) : ""))}`}>Sign in again</Link>}
        </p>
      )}

      <div className={styles.row}>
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
            required
            aria-invalid={wrong}
            aria-describedby={wrong ? errorId : undefined}
            value={code}
            onChange={(event) => setCode(event.target.value)}
          />
        </label>

        <button ref={button} className={`button ${styles.go}`} type="submit" disabled={pending}>
          {pending ? "Joining..." : "Join"}
        </button>
      </div>
    </form>
  );
}
