"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { dayText, dollarsOf, everyText, planName, priceText, type Billing, type Interval } from "@/lib/billing";
import { loadPaddle, onPaddleEvent } from "@/lib/paddle";
import { planStats, type plans } from "@/lib/site-data";

import styles from "./checkout.module.css";

type Plan = (typeof plans)[number];

type CheckoutFormProps = {
  plan: Plan;
  interval: Interval;
  current: Plan;
  gameCount: number;
  billing: Billing;
};

const frame = "paddle-checkout";

// The payment page: a first plan opens the checkout of Paddle in the page, a plan that is paid already changes through the backend
export function CheckoutForm({ plan, interval, current, gameCount, billing }: CheckoutFormProps) {
  const router = useRouter();
  const subscription = billing.enabled ? billing.subscription : null;
  const free = plan.id === "solo";
  const held = subscription?.paidPlan ?? current.id;
  const up = dollarsOf(plan.id) > dollarsOf(held);
  const [pending, setPending] = useState(false);
  const [opened, setOpened] = useState(false);
  const [paid, setPaid] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const waiting = useRef(false);

  // After Paddle took the payment its webhook gives the plan, the page waits for it a little and goes back to the plans
  useEffect(
    () =>
      onPaddleEvent((event) => {
        if (event.name !== "checkout.completed" || waiting.current) {
          return;
        }

        waiting.current = true;
        setPaid(true);

        const started = Date.now();
        const look = async () => {
          const response = await fetch("/api/billing", { cache: "no-store" }).catch(() => null);
          const body = response?.ok ? ((await response.json()) as Billing) : null;

          if ((body?.enabled && body.subscription?.plan === plan.id) || Date.now() - started > 60_000) {
            router.push("/dashboard/plans");
            router.refresh();
            return;
          }

          setTimeout(() => void look(), 1500);
        };

        void look();
      }),
    [plan.id, router],
  );

  async function send(path: string, body: object) {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
      const answer = (await response.json().catch(() => ({}))) as { error?: string; message?: string; transactionId?: string };

      if (!response.ok) {
        setProblem(
          answer.error === "payment_failed"
            ? "Your card was declined, so nothing changed. Update your card in Card and invoices on the plans page and try again."
            : answer.error === "too_many_games"
              ? `You have ${gameCount} games, which is more than ${plan.name} allows.`
              : answer.error === "too_much_data"
                ? `Your saved data is bigger than ${plan.name} allows. Free some space first.`
                : answer.error === "payment_overdue"
                  ? "Your last payment didn't go through. Update your card first, then change your plan."
                  : answer.error === "email_required"
                    ? "Your account has no email yet, Paddle sends the invoices to one. The admin adds it on the Setup page of the admin side."
                    : (answer.message ?? "Something went wrong. Try again."),
        );
        setPending(false);
        return null;
      }

      return answer;
    } catch {
      setProblem("Can't reach the server. Check your connection.");
      setPending(false);
      return null;
    }
  }

  // The backend makes the transaction for this account, Paddle.js shows its checkout in the frame below
  async function openCheckout() {
    if (!billing.enabled) {
      return;
    }

    const answer = await send("/api/billing/checkout", { plan: plan.id, interval });

    if (!answer?.transactionId) {
      return;
    }

    try {
      const paddle = await loadPaddle(billing.environment, billing.clientToken);

      paddle.Checkout.open({
        transactionId: answer.transactionId,
        settings: {
          displayMode: "inline",
          frameTarget: frame,
          frameInitialHeight: "450",
          frameStyle: "width: 100%; min-width: 312px; background-color: transparent; border: none;",
          theme: "light",
          variant: "one-page",
        },
      });
      setOpened(true);
    } catch {
      setProblem("The checkout of Paddle didn't load. Check that nothing blocks cdn.paddle.com and try again.");
    }

    setPending(false);
  }

  async function confirm() {
    if (subscription && free) {
      const answer = await send("/api/billing/cancel", {});

      if (answer) {
        router.push("/dashboard/plans");
        router.refresh();
      }

      return;
    }

    if (subscription) {
      const answer = await send("/api/billing/change", { plan: plan.id, interval });

      if (answer) {
        router.push("/dashboard/plans");
        router.refresh();
      }

      return;
    }

    // No subscription and nothing to pay: the server takes a cheaper plan at once
    const answer = await send("/api/plan", { plan: plan.id });

    if (answer) {
      router.push("/dashboard");
      router.refresh();
    }
  }

  const price = free ? 0 : dollarsOf(plan.id, interval);
  const before = planStats[current.id];
  const after = planStats[plan.id];
  const ends = dayText(subscription?.paidUntil ?? subscription?.periodEndsAt ?? null);
  const needsCheckout = !free && !subscription;

  let title = up ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;
  let lead = "Nothing to pay, your games stay as they are.";

  if (plan.id === current.id && subscription) {
    title = `Switch to ${interval === "year" ? "yearly" : "monthly"}`;
    lead = `${current.name} stays. From ${ends} you pay ${priceText(plan.id, interval)} ${everyText(interval)}.`;
  } else if (needsCheckout) {
    lead = `${priceText(plan.id, interval)} today, then ${everyText(interval)} on the same day. Cancel any time.`;
  } else if (subscription && free) {
    title = "Cancel your subscription";
    lead = `You keep ${planName(held)} until ${ends}, then your account moves to Solo. Nothing is charged after that.`;
  } else if (subscription && up) {
    lead = `You pay the difference for the rest of this period now, then ${priceText(plan.id, interval)} ${everyText(interval)}.`;
  } else if (subscription) {
    lead = `You keep ${planName(held)} until ${ends}. ${plan.name} starts then at ${priceText(plan.id, interval)} ${everyText(interval)}.`;
  }

  return (
    <div className={styles.page}>
      <Link className={styles.back} href="/dashboard/plans">
        <Arrow />
        All plans
      </Link>

      <div className={styles.layout}>
        <section className={styles.main} aria-label={needsCheckout ? "Payment" : "Change of plan"}>
          <h1>{title}</h1>
          <p className={styles.lead}>{lead}</p>

          {needsCheckout && !billing.enabled ? (
            <p className={`${styles.notice} ${styles.spaced}`} role="status">
              Payments aren&apos;t set up on this server, so plans can&apos;t be bought here. The admin of the server can give you {plan.name}.
            </p>
          ) : needsCheckout ? (
            <div className={styles.form}>
              {paid ? (
                <p className={`${styles.notice} ${styles.spaced}`} role="status">
                  Payment received. Turning on {plan.name} for your account...
                </p>
              ) : (
                !opened && (
                  <button className={`${styles.pay} ${styles.spaced}`} type="button" disabled={pending} onClick={() => void openCheckout()}>
                    <svg viewBox="0 0 24 24" aria-hidden="true">
                      <path d="M7 11V8a5 5 0 0110 0v3M5.5 11h13v9h-13z" />
                    </svg>
                    {pending ? "One moment..." : "Continue to payment"}
                  </button>
                )
              )}

              {/* Paddle.js draws its checkout here, the card goes to Paddle and never to this site */}
              <div className={`${frame} ${styles.paddle}`} hidden={!opened || paid} />

              {problem && (
                <p className={styles.problem} role="alert">
                  {problem}
                </p>
              )}
              <p className={styles.fine}>Paddle takes the payment, handles the taxes and sends the invoice. The card never reaches this server.</p>
            </div>
          ) : (
            <div className={styles.form}>
              {!subscription && (
                <p className={styles.plain}>
                  You leave {current.name} and keep everything that fits in {plan.name}. If your games or saves are bigger than {plan.name} allows, free some room first.
                </p>
              )}
              {problem && (
                <p className={styles.problem} role="alert">
                  {problem}
                </p>
              )}
              <button className={`${styles.pay} ${styles.spaced}`} type="button" disabled={pending} onClick={() => void confirm()}>
                {pending ? "One moment..." : subscription && free ? "Cancel at the end of the period" : subscription ? "Confirm the change" : `Move to ${plan.name}`}
              </button>
            </div>
          )}
        </section>

        <aside className={styles.summary} aria-label="Order">
          <Image className={styles.hero} src="/characters/rpg.webp" width={720} height={900} alt="" priority />

          <h2>{plan.name}</h2>
          <p className={styles.price}>
            {free ? plan.price : priceText(plan.id, interval)}
            <span>{free ? plan.note : everyText(interval)}</span>
          </p>

          <ul className={styles.stats}>
            {after.map((stat, index) => (
              <li key={stat.label}>
                <span>{stat.label}</span>
                <b>
                  <s>{before[index]?.value}</s>
                  <Arrow to="right" />
                  {stat.value}
                </b>
              </li>
            ))}
          </ul>

          <dl className={styles.total}>
            <div>
              <dt>Today</dt>
              <dd>{needsCheckout ? `$${price.toFixed(2)}` : subscription && up ? "The difference" : "$0.00"}</dd>
            </div>
            <div>
              <dt>{interval === "year" ? "Every year" : "Every month"}</dt>
              <dd>${price.toFixed(2)}</dd>
            </div>
          </dl>
        </aside>
      </div>
    </div>
  );
}
