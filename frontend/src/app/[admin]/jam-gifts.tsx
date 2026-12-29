"use client";

import { useCallback, useEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import type { Language } from "@/lib/i18n";
import type { AdminJam, AdminJamGifts, JamGift } from "@/lib/jams";
import { planName, type Plan } from "@/lib/plans";

import { localeOf, useFocusBack, whenOf, type Ask, type JamWords } from "./jam-tools";
import styles from "./jams.module.css";
import { usePlans } from "./plans-context";

const waits = (gift: JamGift) => !gift.doneAt && !gift.cancelledAt && !gift.begunAt;

// The gifts of one jam. The server hands them out by itself, so the list is read again while one is on its way
export function useJamGifts(jam: AdminJam, ask: Ask) {
  const [known, setKnown] = useState<AdminJamGifts | null>(null);
  const [problem, setProblem] = useState<string | null>(null);

  const load = useCallback(async () => {
    const answer = await ask<AdminJamGifts>(`/gifts?${new URLSearchParams({ id: jam.id })}`);

    if (answer.ok) {
      setKnown(answer.body);
      setProblem(null);
    } else {
      setProblem(answer.text);
    }
  }, [ask, jam.id]);

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  useEffect(() => {
    const going = known?.gifts.some((gift) => !gift.doneAt && !gift.cancelledAt && (gift.begunAt || !gift.atEnd || jam.over) && (gift.plan || known.balance));

    if (!going) {
      return;
    }

    const next = window.setTimeout(() => void load(), 3000);

    return () => window.clearTimeout(next);
  }, [known, jam.over, load]);

  return { known, problem, load };
}

// What a gift is in a few words, like the name of a plan and "3 months"
function whatOf(gift: JamGift, plans: Plan[], words: JamWords["gift"], language: Language) {
  if (gift.plan) {
    const name = planName(plans, gift.plan);

    return (gift.months === 1 ? words.plans[0] : words.plans[1]).replace("{plan}", () => name).replace("{months}", String(gift.months));
  }

  const amount = new Intl.NumberFormat(localeOf(language), { style: "currency", currency: "USD", minimumFractionDigits: gift.cents % 100 === 0 ? 0 : 2 }).format(gift.cents / 100);

  return words.amount.replace("{amount}", () => amount);
}

function stateOf(gift: JamGift, jam: AdminJam, balance: boolean, words: JamWords["gift"], language: Language) {
  if (gift.cancelledAt) {
    return words.cancelled.replace("{date}", whenOf(gift.cancelledAt, language));
  }

  const counts = [
    ...(gift.skipped > 0 ? [words.skipped.replace("{skipped}", String(gift.skipped))] : []),
    ...(gift.failed > 0 ? [words.failed.replace("{failed}", String(gift.failed))] : []),
  ];

  if (gift.doneAt) {
    return [words.done.replace("{date}", whenOf(gift.doneAt, language)).replace("{given}", String(gift.given)), ...counts].join(", ");
  }

  if (gift.atEnd && !gift.begunAt && !jam.over) {
    return words.planned.replace("{date}", whenOf(jam.endsAt, language));
  }

  if (!gift.plan && !balance) {
    return words.paused;
  }

  return gift.begunAt ? [words.going.replace("{given}", String(gift.given)), ...counts].join(", ") : words.soon;
}

type JamGiftsProps = {
  jam: AdminJam;
  gifts: ReturnType<typeof useJamGifts>;
  ask: Ask;
  words: JamWords;
  language: Language;
};

// What the people of a jam got and will get. It isn't there while there is none
export function JamGifts({ jam, gifts: { known, problem, load }, ask, words, language }: JamGiftsProps) {
  const plans = usePlans();
  const [asked, setAsked] = useState<JamGift | null>(null); // The one that would be cancelled
  const [busy, setBusy] = useState(false);
  const [refused, setRefused] = useState<string | null>(null);
  const title = useRef<HTMLHeadingElement>(null);
  const startedBy = useFocusBack(asked !== null, title);
  const text = words.gift;

  if (!problem && !known?.gifts.length) {
    return null;
  }

  async function cancel(gift: JamGift) {
    setBusy(true);
    setRefused(null);

    const answer = await ask("/gift/cancel", { giftId: gift.id });

    if (!answer.ok) {
      setRefused(answer.text);
    }

    await load();
    setBusy(false);
    setAsked(null);
  }

  return (
    <section className={styles.card}>
      <h2 ref={title} tabIndex={-1}>
        {text.list}
      </h2>

      {known && known.gifts.length > 0 && (
        <ul className={styles.list} aria-label={text.list}>
          {known.gifts.map((gift) => {
            const what = whatOf(gift, plans, text, language);
            const who = gift.person ? gift.person.name || gift.person.email : text.audiences[gift.audience === "game" ? "game" : "all"];

            return (
              <li key={gift.id} className={styles.gift} data-out={gift.cancelledAt !== null}>
                <span className={styles.who}>
                  <b>{what}</b>
                  <small>{who}</small>
                </span>

                <span className={styles.who}>
                  <small>{stateOf(gift, jam, known.balance, text, language)}</small>
                </span>

                {waits(gift) && (
                  <button
                    className={styles.plain}
                    type="button"
                    aria-label={`${text.cancel}: ${what}, ${who}`}
                    onClick={(event) => {
                      startedBy(event.currentTarget);
                      setAsked(gift);
                    }}
                  >
                    {words.cancel}
                  </button>
                )}
              </li>
            );
          })}
        </ul>
      )}

      {known?.gifts.some((gift) => gift.skipped > 0) && <p className={styles.hint}>{text.listText}</p>}

      {(problem || refused) && (
        <p className={styles.problem} role="alert">
          {refused ?? problem}
        </p>
      )}

      {problem && (
        <button className={styles.more} type="button" onClick={() => void load()}>
          {words.again}
        </button>
      )}

      {asked && (
        <ConfirmDialog
          title={text.cancelTitle}
          text={text.cancelText}
          action={text.cancel}
          cancel={text.keep}
          waiting={words.waiting}
          pending={busy}
          onConfirm={() => void cancel(asked)}
          onClose={() => setAsked(null)}
        />
      )}
    </section>
  );
}
