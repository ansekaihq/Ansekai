"use client";

import Link from "next/link";
import { useState } from "react";

import { everyText, money, priceText, trialText, twelveMonthsText, type Interval, type Offers, type Subscription } from "@/lib/billing";
import type { CustomPlan } from "@/lib/jams";
import { plans, type PlanId } from "@/lib/site-data";

import { PlanJams } from "./plan-jams";
import styles from "./plans.module.css";

type PlanPickerProps = {
  current: PlanId;
  subscription: Subscription | null;
  yearly: boolean; // Paddle sells years too
  offers: Offers | null; // Prices and trials as Paddle sells them
  mails: boolean; // Games can write from an address of ours, the plans say how much a day
  custom: CustomPlan | null; // Game jams give the account more, then none of the three is all it has
};

// Every change goes through the payment page, a plan never changes with one click
export function PlanPicker({ current, subscription, yearly, offers, mails, custom }: PlanPickerProps) {
  const [interval, pickInterval] = useState<Interval>(subscription?.interval ?? "month");
  const currentIndex = plans.findIndex((plan) => plan.id === current);

  return (
    <>
      {yearly && (
        <div className={styles.intervals} role="radiogroup" aria-label="Billing">
          {(["month", "year"] as const).map((option) => (
            <button key={option} type="button" role="radio" aria-checked={interval === option} className={interval === option ? styles.picked : ""} onClick={() => pickInterval(option)}>
              {option === "month" ? "Monthly" : "Yearly"}
            </button>
          ))}
        </div>
      )}

      <ul className={styles.plans}>
        {plans.map((plan, index) => {
          const free = plan.id === "solo";
          const active = plan.id === current && (free || !subscription || subscription.interval === interval);
          // A trial is for a first subscription
          const trial = free || subscription ? "" : trialText(offers?.[plan.id]?.[interval]?.trial ?? null);
          const label = active ? (custom ? "Yours, with a jam beside it" : "Your plan") : index > currentIndex ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;

          return (
            <li key={plan.id} className={`${styles.plan} ${plan.id === current && !custom ? styles.active : ""}`}>
              <h2>
                {plan.name}
                {plan.id === current && !custom && <span>Current plan</span>}
              </h2>
              {/* A trial strikes the price through: nothing for its time, the price after it */}
              <p className={styles.price}>
                {!free && (trial || interval === "year") && <s className={styles.struck}>{trial ? priceText(plan.id, interval, offers) : twelveMonthsText(plan.id, offers)}</s>}
                {free ? plan.price : trial ? money(0, offers?.[plan.id]?.[interval]?.currency) : priceText(plan.id, interval, offers)}
              </p>
              <p className={styles.note}>{free ? plan.note : trial ? `${trial}, then ${priceText(plan.id, interval, offers)} ${everyText(interval)}` : everyText(interval)}</p>

              <ul className={styles.perks}>
                {[...plan.perks, ...(mails && plan.mailsADay > 0 ? [`${plan.mailsADay.toLocaleString("en")} mails a day from an address of ours`] : [])].map((perk) => (
                  <li key={perk}>{perk}</li>
                ))}
              </ul>

              {/* A running subscription keeps its plan and interval, another one is bought after it ended */}
              {active || subscription ? (
                <span className={`${styles.choose} ${styles.chosen}`}>{active ? label : "After your subscription ends"}</span>
              ) : (
                <Link
                  className={`${styles.choose} ${index > currentIndex ? styles.up : ""}`}
                  href={`/dashboard/plans/checkout?${new URLSearchParams({ plan: plan.id, ...(free ? {} : { interval }) })}`}
                >
                  {label}
                </Link>
              )}
            </li>
          );
        })}
      </ul>

      {custom && <PlanJams custom={custom} current={current} />}

      <p className={styles.billing}>
        {subscription && "A subscription keeps its plan until it ends. To move to another plan or to yearly, cancel it above: you keep it until the end of the period, then you can pick a new one. "}
        Payments go through Paddle, who also handles the taxes and sends the invoices. Use above your plan is charged every week, once it is more than a dollar.
      </p>
    </>
  );
}
