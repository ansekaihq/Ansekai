"use client";

import { useEffect, useRef, useState } from "react";

import { Segmented } from "@/components/ui/segmented";
import { SwitchRow } from "@/components/ui/switch";
import type { Language } from "@/lib/i18n";
import { dollarsText } from "@/lib/plans";

import { useAdmin } from "./admin-calls";
import styles from "./forms.module.css";
import { Mark, type Tone } from "./forms";
import { codesOf, environments, places, type AdminPlan, type Draft, type Environment, type Interval, type Place, type PlansAnswer, type PlanWords, type Trial } from "./plan-draft";

// What Paddle says of one code. Active is missing for a code that is kept, that one was fine when it was saved
type Found = { name?: string; cents: number; currency: string; interval: string | null; frequency: number; trial: Trial | null; active?: boolean };
type Look = { state: "found"; price: Found } | { state: "missing" } | { state: "away" };

export type Judged = { tone?: Tone; text: string; take?: number }; // Take is a price a month in cents the plan could have instead

const pause = 500; // Milliseconds without a key before Paddle is asked
const busyPause = 1500; // The server asks Paddle about three codes at once, one that has to wait is asked again after this
const busyTries = 8;
const intervalOf = (place: Place): Interval => (place === "month" || place === "monthAgain" ? "month" : "year");
const isTwin = (place: Place) => place === "monthAgain" || place === "yearAgain";
const looksLikeCode = (code: string) => /^pri_[a-z0-9]{10,60}$/.test(code);
const keyOf = (environment: Environment, place: Place, code: string) => `${environment} ${intervalOf(place)} ${code}`;

// Asks Paddle about every code that isn't kept yet, a moment after the last key. The answer to a code is asked once
function useLooks(draft: Draft, plan: AdminPlan | null, keys: PlansAnswer["keys"]) {
  const admin = useAdmin();
  const [looks, setLooks] = useState<Record<string, Look>>({});
  const asked = useRef(new Set<string>());

  const kept: Record<string, Look> = {};

  for (const environment of environments) {
    for (const interval of ["month", "year"] as const) {
      const price = plan?.prices?.[environment]?.[interval];

      // One nobody asked Paddle about yet is asked now
      if (price && price.cents !== null) {
        const found = { cents: price.cents, currency: price.currency ?? "USD", interval, frequency: 1 };

        kept[`${environment} ${interval} ${price.id}`] = { state: "found", price: { ...found, trial: price.trial } };

        if (price.again) {
          kept[`${environment} ${interval} ${price.again}`] = { state: "found", price: { ...found, trial: null } };
        }
      }
    }
  }

  const waiting = environments
    .filter((environment) => keys[environment])
    .flatMap((environment) => places.map((place) => ({ code: draft.codes[environment][place].trim(), key: keyOf(environment, place, draft.codes[environment][place].trim()) })))
    .filter(({ code, key }) => looksLikeCode(code) && !kept[key] && !looks[key])
    .map(({ key }) => key)
    .join("\n");

  useEffect(() => {
    if (!waiting) {
      return;
    }

    const timer = window.setTimeout(() => {
      for (const key of waiting.split("\n").filter((one) => !asked.current.has(one))) {
        const [environment, interval, id] = key.split(" ");

        const ask = async (tries: number) => {
          const { ok, body } = await admin.get<Found>(`/api/admin/plans/price?${new URLSearchParams({ environment, interval, id })}`);

          if (body?.error === "paddle_busy" && tries < busyTries) {
            window.setTimeout(() => void ask(tries + 1), busyPause);
            return;
          }

          const look: Look = ok && body ? { state: "found", price: body } : body?.error === "price_not_found" ? { state: "missing" } : { state: "away" };

          setLooks((known) => ({ ...known, [key]: look }));
        };

        asked.current.add(key);
        void ask(0);
      }
    }, pause);

    return () => window.clearTimeout(timer);
  }, [admin, waiting]);

  return { ...looks, ...kept };
}

function lengthOf(trial: Trial, words: PlanWords) {
  const unit = words.trialUnits[trial.interval] ?? [trial.interval, trial.interval];

  return `${trial.frequency} ${unit[trial.frequency === 1 ? 0 : 1]}`;
}

function amountOf(cents: number, currency: string, language: Language) {
  return currency === "USD" ? dollarsText(cents, language) : new Intl.NumberFormat(language === "tr" ? "tr-TR" : "en-US", { style: "currency", currency }).format(cents / 100);
}

/** What stands under each code: what Paddle sells there, or why it can't be this one. */
export function useJudgedCodes(draft: Draft, plan: AdminPlan | null, keys: PlansAnswer["keys"], cents: number, canPrice: boolean, words: PlanWords, language: Language) {
  const looks = useLooks(draft, plan, keys);
  const text = words.look;

  function judge(environment: Environment, place: Place): Judged | null {
    const code = draft.codes[environment][place].trim();
    const interval = intervalOf(place);
    const main = draft.codes[environment][interval].trim();
    const bad = (why: string, take?: number): Judged => ({ tone: "bad", text: why, take });

    if (!code) {
      return null;
    }

    if (!looksLikeCode(code)) {
      return bad(text.shape);
    }

    if (isTwin(place) && !main) {
      return bad(text.twinFirst);
    }

    const look = looks[keyOf(environment, place, code)];

    if (!look) {
      return keys[environment] ? { text: text.asking } : null; // Without its keys nobody can ask
    }

    if (look.state !== "found") {
      return look.state === "missing" ? bad(text.missing) : { tone: "wait", text: text.away };
    }

    const { price } = look;

    if (price.active === false) {
      return bad(text.inactive);
    }

    if (price.interval !== interval || price.frequency !== 1) {
      return bad(interval === "month" ? text.notMonth : text.notYear);
    }

    if (price.currency !== "USD") {
      return bad(text.dollars);
    }

    const amount = amountOf(price.cents, price.currency, language);

    if (isTwin(place)) {
      const first = looks[keyOf(environment, interval, main)];

      if (price.trial) {
        return bad(text.twinTrial);
      }

      if (first?.state === "found" && first.price.cents !== price.cents) {
        return bad(text.twinCents);
      }
    }

    const found = [
      (price.name ? text.found : text.found.replace("{name}, ", "")).replace("{name}", () => price.name ?? "").replace("{price}", () => amount).replace("{every}", text.every[interval]),
      ...(price.trial ? [text.trial.replace("{length}", lengthOf(price.trial, words))] : []),
    ].join(", ");

    // The site says the price of the plan and Paddle takes the one of the code, so real money needs them to be the same
    if (place === "month" && !Number.isFinite(cents)) {
      return { tone: "wait", text: `${found}.`, take: price.cents };
    }

    if (place === "month" && price.cents !== cents) {
      const differs = text.differs.replace("{paddle}", () => amount).replace("{plan}", () => dollarsText(cents, language));

      return environment === "production" ? bad(differs, canPrice ? price.cents : undefined) : { tone: "wait", text: `${found}. ${differs}`, take: canPrice ? price.cents : undefined };
    }

    return { tone: "good", text: found };
  }

  // A pair of codes that is saved already stays as it is, the server doesn't look at it again. What is odd about it is told and holds nothing else back
  function judgeKept(environment: Environment, place: Place): Judged | null {
    const judged = judge(environment, place);
    const saved = codesOf(plan?.prices?.[environment]);
    const interval = intervalOf(place);
    const kept = places.filter((one) => intervalOf(one) === interval).every((one) => draft.codes[environment][one].trim() === saved[one]);

    return judged?.tone === "bad" && kept ? { ...judged, tone: "wait" } : judged;
  }

  return Object.fromEntries(environments.map((environment) => [environment, Object.fromEntries(places.map((place) => [place, judgeKept(environment, place)]))])) as Record<Environment, Record<Place, Judged | null>>;
}

type PlanCodesProps = {
  draft: Draft;
  plan: AdminPlan | null; // Null for a new one
  known: PlansAnswer;
  environment: Environment;
  judged: Record<Environment, Record<Place, Judged | null>>;
  refused: { price: string; text: string } | null; // What the server said to one of the codes
  words: PlanWords;
  language: Language;
  pending: boolean;
  onEnvironment: (environment: Environment) => void;
  onCode: (place: Place, code: string) => void;
  onTake: (cents: number) => void;
  onTrial: (on: boolean) => void;
};

// The codes of Paddle a plan is sold for, in the environment that sells for real and in the one to try
export function PlanCodes({ draft, plan, known, environment, judged, refused, words, language, pending, onEnvironment, onCode, onTake, onTrial }: PlanCodesProps) {
  const codes = draft.codes[environment];
  const running = plan?.prices?.[known.environment];
  const trial = running?.month?.trial ?? running?.year?.trial ?? null;

  return (
    <section className={styles.card}>
      <div className={styles.head}>
        <h2>{words.groups.codes}</h2>
        <Segmented label={words.groups.codes} value={environment} options={environments.map((id) => ({ id, label: words.environments[id] }))} onChange={onEnvironment} />
      </div>
      <p className={styles.soft}>{words.codesText}</p>
      {!known.keys[environment] && <p className={styles.problem}>{words.noKeys}</p>}

      <div className={styles.two}>
        {places.map((place) => {
          const code = codes[place];
          const said: Judged | null = refused && code.trim() === refused.price ? { tone: "bad", text: refused.text } : judged[environment][place];

          return (
            <div key={`${environment} ${place}`} className={styles.field} data-wrong={said?.tone === "bad"}>
              <span id={`code-${place}`}>{words.prices[place]}</span>
              <input
                className={styles.code}
                type="text"
                autoComplete="off"
                autoCapitalize="none"
                spellCheck={false}
                maxLength={80}
                placeholder="pri_..."
                aria-labelledby={`code-${place}`}
                aria-describedby={said ? `look-${place}` : undefined}
                aria-invalid={said?.tone === "bad" || undefined}
                disabled={!known.keys[environment] && code === ""}
                value={code}
                onChange={(event) => onCode(place, event.target.value.trim())}
              />
              {said && (
                <span className={styles.look} id={`look-${place}`} data-tone={said.tone} role={said.tone === "bad" ? "alert" : "status"}>
                  {said.tone && said.tone !== "wait" && <Mark good={said.tone === "good"} />}
                  <span>
                    {said.text}
                    {said.take !== undefined && (
                      <button type="button" onClick={() => onTake(said.take ?? 0)}>
                        {words.look.take.replace("{paddle}", () => dollarsText(said.take ?? 0, language))}
                      </button>
                    )}
                  </span>
                </span>
              )}
            </div>
          );
        })}
      </div>

      {plan && <SwitchRow label={words.trial} text={trial ? words.trialText.replace("{length}", lengthOf(trial, words)) : words.trialNone} checked={plan.trial && trial !== null} onChange={(on) => !pending && trial && onTrial(on)} />}
    </section>
  );
}
