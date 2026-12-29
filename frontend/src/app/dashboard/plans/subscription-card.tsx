"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import { dayText, everyText, money, type Subscription, type UsageCharge } from "@/lib/billing";
import { planName, type Plan } from "@/lib/plans";

import styles from "./plans.module.css";

const chargeWords: Record<UsageCharge["status"], string> = {
  charged: "Charged",
  waiting: "Waiting for the payment to go through",
  failed: "Couldn't charge, tried again soon",
  uncollectible: "Not charged",
  unsure: "On its way to Paddle",
};

const reasonWords: Record<UsageCharge["reason"], string> = {
  week: "Weekly",
  cancel: "Before the cancel",
  end: "Before the subscription ended",
};

function monthText(month: string) {
  return new Date(`${month}-01T00:00:00Z`).toLocaleDateString("en-GB", { month: "long", year: "numeric", timeZone: "UTC" });
}

// The subscription of the account: what it pays, when it renews or ends, and the door to Paddle for the card and the invoices
export function SubscriptionCard({
  subscription,
  others,
  charges,
  plans,
}: {
  subscription: Subscription | null;
  others: Subscription[];
  charges: UsageCharge[];
  plans: Pick<Plan, "id" | "name">[]; // The names, for a server that doesn't say them with the subscription yet
}) {
  // Those that already end cost nothing more
  const paidTwice = others.filter((other) => !other.cancelAt);
  const router = useRouter();
  const [pending, setPending] = useState<"" | "portal" | "cancel" | "resume">("");
  const [problem, setProblem] = useState<string | null>(null);
  const [confirming, setConfirming] = useState(false);

  async function post(path: "portal" | "cancel" | "resume") {
    setPending(path);
    setProblem(null);

    try {
      const response = await fetch(`/api/billing/${path}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(path === "resume" ? { subscriptionId: subscription?.id } : {}) });
      const body = (await response.json().catch(() => ({}))) as { url?: string; message?: string };

      if (!response.ok) {
        setProblem(body.message ?? "Paddle didn't answer. Try again in a moment.");
      } else if (path === "portal" && body.url) {
        window.open(body.url, "_blank", "noopener");
      } else {
        setConfirming(false);
        router.refresh();
      }
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending("");
  }

  if (!subscription && charges.length === 0) {
    return null;
  }

  const nameOf = (one: Subscription) => one.planName ?? planName(plans, one.plan);
  const name = subscription ? nameOf(subscription) : "";
  const paidName = subscription?.paidPlan ? (subscription.paidPlanName ?? planName(plans, subscription.paidPlan)) : "";
  // What it really costs, never what the plan is sold for now. Before Paddle was asked about it nobody knows, then the line goes without
  const price = subscription && typeof subscription.cents === "number" ? `${money(subscription.cents / 100, subscription.currency ?? undefined)} ${everyText(subscription.interval)}` : "";

  return (
    <section className={styles.subscription} aria-label="Subscription">
      {subscription && (
        <>
          <div className={styles.subscriptionHead}>
            <div>
              <h2>
                {paidName || name}, {subscription.interval === "year" ? "yearly" : "monthly"}
              </h2>
              <p>
                {subscription.cancelAt
                  ? `Ends on ${dayText(subscription.cancelAt)}, then your account moves to Solo.`
                  : subscription.paidPlan
                    ? `${paidName} until ${dayText(subscription.paidUntil)}, then ${name}${price && ` at ${price}`}.`
                    : subscription.status === "trialing"
                      ? `Free trial until ${dayText(subscription.periodEndsAt)}${price && `, then ${price}`}.`
                      : `${price ? `${price}, renews` : "Renews"} on ${dayText(subscription.periodEndsAt)}.`}
              </p>
            </div>

            <div className={styles.subscriptionActions}>
              <button type="button" className={styles.quiet} disabled={pending !== ""} onClick={() => void post("portal")}>
                {pending === "portal" ? "Opening..." : "Card and invoices"}
              </button>

              {subscription.cancelAt ? (
                <button type="button" className={styles.quiet} disabled={pending !== ""} onClick={() => void post("resume")}>
                  {pending === "resume" ? "One moment..." : `Keep ${name}`}
                </button>
              ) : confirming ? (
                <button type="button" className={styles.danger} disabled={pending !== ""} onClick={() => void post("cancel")}>
                  {pending === "cancel" ? "Canceling..." : "Yes, cancel"}
                </button>
              ) : (
                <button type="button" className={styles.quiet} disabled={pending !== ""} onClick={() => setConfirming(true)}>
                  Cancel subscription
                </button>
              )}
            </div>
          </div>

          {confirming && !subscription.cancelAt && (
            <p className={styles.fine}>
              You keep {name} until {dayText(subscription.periodEndsAt)}, nothing is charged after that.{paidTwice.length > 0 && " Every subscription of your account ends with it."} Use above the plan that wasn&apos;t charged yet is charged now, when it is more than $1. You can change your mind until then.
            </p>
          )}

          {!subscription.cancelAt && paidTwice.length > 0 && (
            <p className={styles.warning} role="alert">
              You also pay for {paidTwice.map((other) => `${nameOf(other)} (${other.interval === "year" ? "yearly" : "monthly"})`).join(" and ")}, two checkouts may have been open at once. One is enough: cancel, that ends both, then press Keep to go on with one. Write to us about the payment of the other.
            </p>
          )}

          {subscription.status === "past_due" && (
            <p className={styles.warning} role="alert">
              Your last payment didn&apos;t go through. Paddle tries again over the next days, update your card to keep {name}.
            </p>
          )}
        </>
      )}

      {problem && (
        <p className={styles.error} role="alert">
          {problem}
        </p>
      )}

      {charges.length > 0 && (
        <div className={styles.charges}>
          <h3>Use above your plan</h3>
          <ul>
            {charges.map((charge) => (
              <li key={charge.at}>
                <span>
                  {dayText(charge.at)}, {Object.keys(charge.months).map(monthText).join(" and ")}
                </span>
                <b>${(charge.cents / 100).toFixed(2)}</b>
                <small>
                  {reasonWords[charge.reason]} · {charge.fromBalance ? "Paid from your balance" : chargeWords[charge.status]}
                  {charge.refundedCents > 0 && ` · $${(charge.refundedCents / 100).toFixed(2)} refunded`}
                </small>
              </li>
            ))}
          </ul>
        </div>
      )}
    </section>
  );
}
