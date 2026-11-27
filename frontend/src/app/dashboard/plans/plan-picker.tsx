"use client";

import Link from "next/link";
import { useState } from "react";

import { everyText, money, priceText, trialText, twelveMonthsText, type Interval, type Offers, type Subscription } from "@/lib/billing";
import { plans, type PlanId } from "@/lib/site-data";

import styles from "./plans.module.css";

type PlanPickerProps = {
  current: PlanId;
  subscription: Subscription | null;
  yearly: boolean; // Paddle sells years too
  offers: Offers | null; // Prices and trials as Paddle sells them
};

// Every change goes through the payment page, a plan never changes with one click
export function PlanPicker({ current, subscription, yearly, offers }: PlanPickerProps) {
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
          // A trial is for a first subscription, a running one changes without one
          const trial = free || subscription ? "" : trialText(offers?.[plan.id]?.[interval]?.trial ?? null);
          const otherInterval = plan.id === current && !active;
          const label = active
            ? "Your plan"
            : otherInterval
              ? `Switch to ${interval === "year" ? "yearly" : "monthly"}`
              : index > currentIndex
                ? `Upgrade to ${plan.name}`
                : `Move to ${plan.name}`;

          return (
            <li key={plan.id} className={`${styles.plan} ${plan.id === current ? styles.active : ""}`}>
              <h2>
                {plan.name}
                {plan.id === current && <span>Current plan</span>}
              </h2>
              {/* A trial strikes the price through: nothing for its time, the price after it */}
              <p className={styles.price}>
                {!free && (trial || interval === "year") && <s className={styles.struck}>{trial ? priceText(plan.id, interval, offers) : twelveMonthsText(plan.id, offers)}</s>}
                {free ? plan.price : trial ? money(0, offers?.[plan.id]?.[interval]?.currency) : priceText(plan.id, interval, offers)}
              </p>
              <p className={styles.note}>{free ? plan.note : trial ? `${trial}, then ${priceText(plan.id, interval, offers)} ${everyText(interval)}` : everyText(interval)}</p>

              <ul className={styles.perks}>
                {plan.perks.map((perk) => (
                  <li key={perk}>{perk}</li>
                ))}
              </ul>

              {active ? (
                <span className={`${styles.choose} ${styles.chosen}`}>{label}</span>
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

      <p className={styles.billing}>
        Payments go through Paddle, who also handles the taxes and sends the invoices. Use above your plan is charged once a month, after the month ends.
      </p>
    </>
  );
}
