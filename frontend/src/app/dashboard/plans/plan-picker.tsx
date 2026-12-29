"use client";

import Link from "next/link";
import { useState } from "react";

import { everyText, money, priceText, shownInterval, trialText, twelveMonthsText, type Interval, type Intervals, type Offers, type Subscription } from "@/lib/billing";
import type { CustomPlan } from "@/lib/jams";
import { byPrice, columnsFor, dollarsText, freePlan, perksOf, type OwnPlan, type Plan } from "@/lib/plans";

import { PlanJams } from "./plan-jams";
import styles from "./plans.module.css";

type PlanPickerProps = {
  plans: Plan[]; // Those that are sold
  own: OwnPlan; // It stands here also when nobody can buy it anymore
  credit: number | null; // What the own plan pays of the use of a month, in cents. Null while payments are off
  subscription: Subscription | null;
  intervals: Intervals | null; // What Paddle sells, null while payments are off
  offers: Offers | null; // Prices and trials as Paddle sells them
  mails: boolean; // Games can write from an address of ours, the plans say how much a day
  custom: CustomPlan | null; // Game jams give the account more, then none of the plans is all it has
};

// Every change goes through the payment page, a plan never changes with one click
export function PlanPicker({ plans, own, credit, subscription, intervals, offers, mails, custom }: PlanPickerProps) {
  const [wanted, pickInterval] = useState<Interval>(subscription?.interval ?? "month");
  // A paid plan without a code of Paddle would lead nowhere
  const sold = plans.filter((plan) => plan.id === freePlan || plan.id === own.id || intervals === null || Boolean(intervals[plan.id]?.length));
  const shown: (OwnPlan | Plan)[] = byPrice(sold.some((plan) => plan.id === own.id) ? sold : [...sold, own]);
  const yearly = Boolean(intervals && shown.some((plan) => intervals[plan.id]?.includes("year")));
  const columns = columnsFor(shown.length);

  return (
    <>
      {yearly && (
        <div className={styles.intervals} role="radiogroup" aria-label="Billing">
          {(["month", "year"] as const).map((option) => (
            <button key={option} type="button" role="radio" aria-checked={wanted === option} className={wanted === option ? styles.picked : ""} onClick={() => pickInterval(option)}>
              {option === "month" ? "Monthly" : "Yearly"}
            </button>
          ))}
        </div>
      )}

      <ul className={styles.plans} data-columns={columns} style={{ "--columns": columns } as React.CSSProperties}>
        {shown.map((plan) => {
          const free = plan.id === freePlan;
          const mine = plan.id === own.id;
          // A plan somebody was given can be another one than the plan the account pays for
          const paid = mine && subscription?.plan === plan.id ? subscription : null;
          const interval = paid ? wanted : shownInterval(plan, wanted, intervals);
          const active = mine && (free || !paid || paid.interval === interval);
          const up = plan.cents > own.cents;
          // A trial is for a first subscription
          const trial = free || subscription ? "" : trialText(offers?.[plan.id]?.[interval]?.trial ?? null);
          // Who pays for it sees what it really costs, the plan can be sold for another price by now
          const price = free
            ? money(plan.cents / 100)
            : paid?.interval === interval && typeof paid.cents === "number"
              ? money(paid.cents / 100, paid.currency ?? undefined)
              : priceText(plan, interval, offers);
          const label = active ? (custom ? "Yours, with a jam beside it" : "Your plan") : up ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;
          const about = "note" in plan ? plan.note?.en : "";
          const perks = plan.limits ? perksOf({ limits: plan.limits }, "en", mails) : credit === null ? [] : [`${dollarsText(credit, "en")} of use included a month`];
          const stopped = mine && !plans.some((one) => one.id === own.id);

          return (
            <li key={plan.id} className={`${styles.plan} ${mine && !custom ? styles.active : ""}`}>
              <h2>
                {plan.name}
                {mine && !custom && <span>Current plan</span>}
              </h2>
              {/* A trial strikes the price through: nothing for its time, the price after it */}
              <p className={styles.price}>
                {!free && (trial || interval === "year") && <s className={styles.struck}>{trial ? price : twelveMonthsText(plan, offers)}</s>}
                {trial ? money(0, offers?.[plan.id]?.[interval]?.currency) : price}
              </p>
              {!free && <p className={styles.note}>{trial ? `${trial}, then ${price} ${everyText(interval)}` : everyText(interval)}</p>}
              {about && <p className={`${styles.note} ${free ? "" : styles.about}`}>{about}</p>}
              {stopped && <p className={`${styles.note} ${styles.about}`}>This plan isn&apos;t sold anymore. You keep it as it is.</p>}

              <ul className={styles.perks}>
                {perks.map((perk) => (
                  <li key={perk}>{perk}</li>
                ))}
              </ul>

              {/* A running subscription keeps its plan and interval, another one is bought after it ended */}
              {active || subscription ? (
                <span className={`${styles.choose} ${styles.chosen}`}>{active ? label : "After your subscription ends"}</span>
              ) : (
                <Link
                  className={`${styles.choose} ${up ? styles.up : ""}`}
                  href={`/dashboard/plans/checkout?${new URLSearchParams({ plan: plan.id, ...(free ? {} : { interval }) })}`}
                >
                  {label}
                </Link>
              )}
            </li>
          );
        })}
      </ul>

      {custom && <PlanJams custom={custom} beside={own.name} />}

      <p className={styles.billing}>
        {subscription && "A subscription keeps its plan until it ends. To move to another plan or to yearly, cancel it above: you keep it until the end of the period, then you can pick a new one. "}
        Payments go through Paddle, who also handles the taxes and sends the invoices. Use above your plan is charged every week, once it is more than a dollar.
      </p>
    </>
  );
}
