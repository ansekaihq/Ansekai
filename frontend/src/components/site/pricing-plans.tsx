"use client";

import Link from "next/link";
import { useState } from "react";

import styles from "@/app/page.module.css";
import { Reveal } from "@/components/motion/reveal";
import { Arrow } from "@/components/ui/arrow";
import { money, priceText, shownInterval, twelveMonthsText, type Interval, type Intervals, type Offer, type Offers } from "@/lib/billing";
import type { LandingContent } from "@/lib/landing";
import type { PlanCard } from "@/lib/plan-cards";
import { columnsFor, freePlan } from "@/lib/plans";

import own from "./pricing-plans.module.css";

type Words = LandingContent["pricing"];

type Props = {
  words: Words;
  cards: PlanCard[]; // The cheapest first
  offers: Offers | null; // What Paddle sells for, null shows the prices of the plans
  intervals: Intervals | null; // What can be bought, null while payments are off
};

function trialTime(trial: NonNullable<Offer["trial"]>, words: Words) {
  const unit = trial.interval === "day" ? (trial.frequency === 1 ? words.day : words.days)
    : trial.interval === "week" ? (trial.frequency === 1 ? words.week : words.weeks)
    : trial.frequency === 1 ? words.month : words.months;

  return `${trial.frequency} ${unit}`;
}

// The plans of the landing: the prices of Paddle with a trial or the savings of a year struck through, the words of the admin around them
export function PricingPlans({ words, cards, offers, intervals }: Props) {
  const [wanted, setWanted] = useState<Interval>("month");
  const yearly = Boolean(intervals && cards.some((card) => intervals[card.id]?.includes("year")));
  const columns = columnsFor(cards.length);

  return (
    <>
      {yearly && (
        <div className={own.intervals} role="radiogroup" aria-label={`${words.monthly} / ${words.yearly}`}>
          {(["month", "year"] as const).map((option) => (
            <button key={option} type="button" role="radio" aria-checked={wanted === option} className={wanted === option ? own.picked : ""} onClick={() => setWanted(option)}>
              {option === "month" ? words.monthly : words.yearly}
            </button>
          ))}
        </div>
      )}

      <ul className={styles.plans} data-columns={columns} style={{ "--columns": columns } as React.CSSProperties}>
        {cards.map((card, index) => {
          const free = card.id === freePlan;
          const interval = shownInterval(card, wanted, intervals);
          const offer = free ? undefined : offers?.[card.id]?.[interval];
          const every = interval === "year" ? words.perYear : words.perMonth;
          let struck = "";
          let price = free ? money(card.cents / 100) : priceText(card, interval, offers);
          let time = free ? "" : every;

          // A trial costs nothing for its time, a year shows what twelve months would cost
          if (offer?.trial) {
            struck = price;
            price = money(0, offer.currency);
            time = words.trial.replace("{time}", trialTime(offer.trial, words)).replace("{price}", () => struck).replace("{every}", every);
          } else if (!free && interval === "year") {
            struck = twelveMonthsText(card, offers);
          }

          return (
            <li key={card.id}>
              <Reveal delay={index * 90} className={styles.planWrap}>
                <div className={`${styles.plan} ${card.featured ? styles.featured : ""}`}>
                  <h3>
                    {card.name}
                    {card.featured && <span className={styles.popular}>{words.popular}</span>}
                  </h3>
                  <p className={styles.price}>
                    {struck && <s className={own.struck}>{struck}</s>}
                    {price}
                  </p>
                  {time && <p className={styles.note}>{time}</p>}
                  {card.note && <p className={styles.note}>{card.note}</p>}
                  <ul>
                    {card.perks.map((perk, perkIndex) => (
                      <li key={perkIndex}>{perk}</li>
                    ))}
                  </ul>
                  <Link className={styles.choose} href="/login">
                    {card.action}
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
