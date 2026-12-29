"use client";

import { useEffect, useId, useRef, useState, type FormEvent } from "react";

import { Segmented } from "@/components/ui/segmented";
import type { AdminJam, JamMember } from "@/lib/jams";

import type { Ask, JamWords } from "./jam-tools";
import styles from "./jams.module.css";
import { PlanChoice } from "./plan-choice";
import { useGivable } from "./plans-context";

type JamGiveProps = {
  jam: AdminJam;
  person: JamMember | null; // Nobody in particular is everybody in the jam
  balance: boolean | null; // Whether payments are on, balance can't be given without them. Null while nobody knows
  ask: Ask;
  words: JamWords;
  onGiven: () => void;
  onFailed: () => void; // It may be there all the same, an answer can get lost
  onClose: () => void;
};

// The dialog that gives a plan for some months or balance, to everybody in a jam or to one of them
export function JamGive({ jam, person, balance, ask, words, onGiven, onFailed, onClose }: JamGiveProps) {
  const paid = useGivable();
  const [picked, setKind] = useState<"plan" | "balance">("plan");
  const [plan, setPlan] = useState(paid[0]?.id ?? "");
  const [months, setMonths] = useState("1");
  const [dollars, setDollars] = useState("10");
  const [audience, setAudience] = useState<"all" | "game">("all");
  const [time, setTime] = useState<"now" | "end">("now");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const modal = useRef<HTMLDialogElement>(null);
  const field = useRef<HTMLInputElement>(null);
  const titleId = useId();
  const fieldId = useId();
  const text = words.gift;
  const kind = paid.length === 0 ? "balance" : picked; // Without a paid plan there is only balance to give

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  async function give(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    const typed = (kind === "plan" ? months : dollars).trim().replace(",", ".");
    const number = (kind === "plan" ? /^\d{1,2}$/ : /^\d{1,4}(\.\d{1,2})?$/).test(typed) ? Number(typed) : NaN;

    if (!(number >= 1 && number <= (kind === "plan" ? 24 : 1000))) {
      setProblem(kind === "plan" ? words.errors.invalid_gift : words.errors.invalid_amount);
      field.current?.focus();
      return;
    }

    setPending(true);
    setProblem(null);

    const answer = await ask("/gift", {
      id: jam.id,
      ...(kind === "plan" ? { plan, months: number } : { cents: Math.round(number * 100) }),
      ...(person ? { audience: "one", userId: person.userId } : { audience, atEnd: time === "end" && !jam.over }),
    });

    setPending(false);

    if (answer.ok) {
      onGiven();
    } else if (answer.text) {
      setProblem(answer.text);
      onFailed();
    }
  }

  return (
    <dialog
      ref={modal}
      className={styles.dialog}
      aria-labelledby={titleId}
      onCancel={(event) => {
        if (pending) {
          event.preventDefault();
        }
      }}
      onClose={onClose}
    >
      <form onSubmit={give} noValidate aria-busy={pending}>
        <h3 id={titleId}>{text.title.replace("{name}", () => (person ? person.name || person.email : jam.name))}</h3>

        {balance ? (
          <div className={styles.field}>
            <span>{text.what}</span>
            <Segmented
              label={text.what}
              value={kind}
              options={(["plan", "balance"] as const).filter((id) => id === "balance" || paid.length > 0).map((id) => ({ id, label: text.kinds[id] }))}
              onChange={(value) => {
                setKind(value);
                setProblem(null);
              }}
            />
          </div>
        ) : (
          balance === false && <p className={styles.hint}>{text.noBalance}</p>
        )}

        {kind === "plan" && (
          <div className={styles.field}>
            <span>{text.plan}</span>
            <PlanChoice label={text.plan} plans={paid} value={plan} onChange={setPlan} />
          </div>
        )}

        <div className={styles.field}>
          <label htmlFor={fieldId}>{kind === "plan" ? text.months : text.dollars}</label>
          <input
            ref={field}
            id={fieldId}
            className={styles.input}
            type="text"
            inputMode={kind === "plan" ? "numeric" : "decimal"}
            autoComplete="off"
            maxLength={7}
            aria-describedby={`${fieldId}-hint`}
            value={kind === "plan" ? months : dollars}
            onChange={(event) => {
              (kind === "plan" ? setMonths : setDollars)(event.target.value);
              setProblem(null);
            }}
          />
          <small className={styles.hint} id={`${fieldId}-hint`}>
            {kind === "plan" ? text.monthsHint : text.dollarsHint}
          </small>
        </div>

        {!person && (
          <div className={styles.field}>
            <span>{text.who}</span>
            <Segmented label={text.who} value={audience} options={(["all", "game"] as const).map((id) => ({ id, label: text.audiences[id] }))} onChange={setAudience} />
            <small className={styles.hint}>{(jam.members === 1 ? text.people[0] : text.people[1]).replace("{count}", String(jam.members))}</small>
          </div>
        )}

        {!person && !jam.over && (
          <div className={styles.field}>
            <span>{text.when}</span>
            <Segmented label={text.when} value={time} options={(["now", "end"] as const).map((id) => ({ id, label: text.times[id] }))} onChange={setTime} />
          </div>
        )}

        <p className={styles.hint}>{person ? text.oneText : time === "end" && !jam.over ? text.endText : text.nowText}</p>

        {problem && (
          <p className={styles.problem} role="alert">
            {problem}
          </p>
        )}

        <div className={styles.ends}>
          <button className={styles.plain} type="button" disabled={pending} onClick={() => modal.current?.close()}>
            {words.cancel}
          </button>
          <button className={styles.dark} type="submit" disabled={pending}>
            {pending ? text.sending : text.send}
          </button>
        </div>
      </form>
    </dialog>
  );
}
