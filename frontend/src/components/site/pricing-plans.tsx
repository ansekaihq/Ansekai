"use client";

import Link from "next/link";
import { useState } from "react";

import styles from "@/app/page.module.css";
import { Reveal } from "@/components/motion/reveal";
import { Arrow } from "@/components/ui/arrow";
import { money, type Interval, type Offer, type Offers } from "@/lib/billing";
import type { LandingContent } from "@/lib/landing";
import type { PlanId } from "@/lib/site-data";

import own from "./pricing-plans.module.css";

type Words = LandingContent["pricing"];

type Props = {
  words: Words;
  ids: (PlanId | undefined)[]; // The plan of each card, the admin writes the words of the cards in this order
  featured: boolean[];
  offers: Offers | null; // What Paddle sells for, null keeps the prices the admin wrote
  yearly: boolean; // Paddle sells years too
};

function trialTime(trial: NonNullable<Offer["trial"]>, words: Words) {
  const unit = trial.interval === "day" ? (trial.frequency === 1 ? words.day : words.days)
    : trial.interval === "week" ? (trial.frequency === 1 ? words.week : words.weeks)
    : trial.frequency === 1 ? words.month : words.months;

  return `${trial.frequency} ${unit}`;
}

// The plans of the landing: the prices of Paddle with a trial or the savings of a year struck through, the words of the admin around them
export function PricingPlans({ words, ids, featured, offers, yearly }: Props) {
  const [interval, setInterval] = useState<Interval>("month");

  return (
    <>
      {yearly && (
        <div className={own.intervals} role="radiogroup" aria-label={`${words.monthly} / ${words.yearly}`}>
          {(["month", "year"] as const).map((option) => (
            <button key={option} type="button" role="radio" aria-checked={interval === option} className={interval === option ? own.picked : ""} onClick={() => setInterval(option)}>
              {option === "month" ? words.monthly : words.yearly}
            </button>
          ))}
        </div>
      )}

      <ul className={styles.plans}>
        {words.plans.map((plan, index) => {
          const id = ids[index];
          const offer = id ? offers?.[id]?.[interval] : undefined;
          const monthly = id ? offers?.[id]?.month : undefined;
          const every = interval === "year" ? words.perYear : words.perMonth;
          let struck = "";
          let price = plan.price;
          let note = plan.note;

          // A trial costs nothing for its time, a year shows what twelve months would cost
          if (offer?.trial) {
            struck = money(offer.cents / 100, offer.currency);
            price = money(0, offer.currency);
            note = words.trial.replace("{time}", trialTime(offer.trial, words)).replace("{price}", struck).replace("{every}", every);
          } else if (offer) {
            struck = interval === "year" && monthly ? money((monthly.cents * 12) / 100, monthly.currency) : "";
            price = money(offer.cents / 100, offer.currency);
            note = every;
          }

          return (
            <li key={index}>
              <Reveal delay={index * 90} className={styles.planWrap}>
                <div className={`${styles.plan} ${featured[index] ? styles.featured : ""}`}>
                  <h3>
                    {plan.name}
                    {featured[index] && <span className={styles.popular}>{words.popular}</span>}
                  </h3>
                  <p className={styles.price}>
                    {struck && <s className={own.struck}>{struck}</s>}
                    {price}
                  </p>
                  <p className={styles.note}>{note}</p>
                  <ul>
                    {plan.perks.map((perk, perkIndex) => (
                      <li key={perkIndex}>{perk}</li>
                    ))}
                  </ul>
                  <Link className={styles.choose} href="/login">
                    {plan.action}
                    <Arrow to="right" />
                  </Link>
                </div>
              </Reveal>
            </li>
          );
        })}
      </ul>
    </>
  );
}
