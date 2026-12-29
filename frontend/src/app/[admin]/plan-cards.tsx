"use client";

import type { Dictionary, Language } from "@/lib/i18n";
import type { LandingContent, PlanWords } from "@/lib/landing";
import { cardsOf, sameName } from "@/lib/plan-cards";
import { byPrice, type Plan } from "@/lib/plans";

import styles from "./admin.module.css";
import forms from "./forms.module.css";

type PlanCardsProps = {
  pricing: LandingContent["pricing"]; // Its plans are the words of the admin, see editableWords
  plans: Plan[];
  language: Language; // Of the words, not of the page
  words: Dictionary["admin"]["cardWords"];
  onChange: (cards: PlanWords[]) => void;
};

/** The words of the admin on the cards of the plans. A field shows what is written there without them, so it is clear what an empty one gives. */
export function PlanCards({ pricing, plans, language, words, onChange }: PlanCardsProps) {
  const cards = pricing.plans;
  const sold = byPrice(plans.filter((plan) => plan.sold));
  const lost = cards.filter((card) => !plans.some((plan) => sameName(plan.name, card.name)));

  function change(name: string, part: Partial<PlanWords>) {
    const known = cards.some((card) => sameName(card.name, name));

    onChange(known ? cards.map((card) => (sameName(card.name, name) ? { ...card, ...part } : card)) : [...cards, { name, note: "", action: "", perks: [], ...part }]);
  }

  return (
    <fieldset className={styles.list}>
      <legend>{words.title}</legend>
      <p className={styles.hint}>{words.text}</p>

      {sold.length === 0 && <p className={styles.hint}>{words.none}</p>}

      {cardsOf({ ...pricing, plans: [] }, sold, language).map((written) => {
        const card = cards.find((one) => sameName(one.name, written.name));

        return (
          <div key={written.id} className={styles.group}>
            <b>{written.name}</b>
            <label className={styles.field}>
              <span>{words.note}</span>
              <input value={card?.note ?? ""} maxLength={200} placeholder={written.note} onChange={(event) => change(written.name, { note: event.target.value })} />
            </label>
            <label className={styles.field}>
              <span>{words.action}</span>
              <input value={card?.action ?? ""} maxLength={80} placeholder={written.action} onChange={(event) => change(written.name, { action: event.target.value })} />
            </label>
            <label className={`${styles.field} ${styles.wide}`}>
              <span>{words.perks}</span>
              <textarea
                rows={Math.max(4, card?.perks.length ?? 0)}
                value={card?.perks.join("\n") ?? ""}
                placeholder={written.perks.join("\n")}
                onChange={(event) => change(written.name, { perks: event.target.value === "" ? [] : event.target.value.split("\n") })}
              />
              {card && card.perks.length > 0 && <small className={styles.hint}>{words.own}</small>}
            </label>
          </div>
        );
      })}

      {lost.map((card) => (
        <div key={card.name} className={forms.line}>
          <span>
            <small>{words.lost.replace("{name}", () => card.name)}</small>
          </span>
          <button className={forms.white} type="button" onClick={() => onChange(cards.filter((one) => one !== card))}>
            {words.remove}
          </button>
        </div>
      ))}
    </fieldset>
  );
}
