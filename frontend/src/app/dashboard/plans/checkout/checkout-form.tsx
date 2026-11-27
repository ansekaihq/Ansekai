"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, useSyncExternalStore } from "react";

import { Arrow } from "@/components/ui/arrow";
import { dayText, dollarsOf, everyText, money, planName, priceText, trialText, twelveMonthsText, type Billing, type Interval } from "@/lib/billing";
import { guessCountry } from "@/lib/countries";
import { loadPaddle, onPaddleEvent, type CheckoutTotals } from "@/lib/paddle";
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

// The language of the browser never changes under the page, nothing to listen to
const subscribeNever = () => () => {};

// The payment page: a first plan opens the checkout of Paddle in the page, a plan that is paid already changes through the backend
export function CheckoutForm({ plan, interval, current, gameCount, billing }: CheckoutFormProps) {
  const router = useRouter();
  const subscription = billing.enabled ? billing.subscription : null;
  const free = plan.id === "solo";
  const held = subscription?.paidPlan ?? current.id;
  const up = dollarsOf(plan.id) > dollarsOf(held);
  const offers = billing.enabled ? billing.offers : null;
  const offer = offers?.[plan.id]?.[interval] ?? null;
  const [pending, setPending] = useState(false);
  const [opened, setOpened] = useState(false);
  const [paid, setPaid] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  // The country guessed from the language of the browser comes picked in the checkout, the buyer changes it there; nothing on the server
  const guessed = useSyncExternalStore(subscribeNever, guessCountry, () => "");
  const [totals, setTotals] = useState<{ currency: string; today: CheckoutTotals; recurring: CheckoutTotals | null } | null>(null);
  const waiting = useRef(false);
  const buyer = useRef<{ customerId: string; priceId: string; userId: string } | null>(null);

  // The totals with the tax of the country, Paddle counts them and the summary shows them
  useEffect(
    () =>
      onPaddleEvent((event) => {
        if ((event.name === "checkout.loaded" || event.name === "checkout.updated") && event.data?.totals) {
          setTotals({ currency: event.data.currency_code ?? "USD", today: event.data.totals, recurring: event.data.recurring_totals ?? null });
        }
      }),
    [],
  );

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
      const answer = (await response.json().catch(() => ({}))) as { error?: string; message?: string; customerId?: string; priceId?: string; userId?: string };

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

  // Paddle.js opens with the customer the backend made and the guessed country, its one page asks the postal code where the country needs it
  async function openCheckout(countryCode: string) {
    if (!billing.enabled || !countryCode) {
      return;
    }

    if (!buyer.current) {
      const answer = await send("/api/billing/checkout", { plan: plan.id, interval });

      if (!answer?.customerId || !answer.priceId || !answer.userId) {
        return;
      }

      buyer.current = { customerId: answer.customerId, priceId: answer.priceId, userId: answer.userId };
    }

    try {
      const paddle = await loadPaddle(billing.environment, billing.clientToken);

      paddle.Checkout.open({
        items: [{ priceId: buyer.current.priceId, quantity: 1 }],
        customer: { id: buyer.current.customerId, address: { countryCode } },
        customData: { user_id: buyer.current.userId },
        settings: {
          displayMode: "inline",
          frameTarget: frame,
          frameInitialHeight: "450",
          frameStyle: "width: 100%; min-width: 286px; background-color: transparent; border: none;",
          theme: "light",
          variant: "one-page",
          allowLogout: false,
          showAddDiscounts: false,
        },
      });
      setOpened(true);
    } catch {
      setProblem("The checkout of Paddle didn't load. Check that nothing blocks cdn.paddle.com and try again.");
    }

    setPending(false);
  }

  // The page opens with the checkout ready, the country guessed from the language of the browser
  useEffect(() => {
    if (!free && !subscription && billing.enabled && guessed) {
      // On the next turn, and only once: the cleanup stops the second run of a development build
      const start = setTimeout(() => void openCheckout(guessed), 0);

      return () => clearTimeout(start);
    }
    // Once, when the page opens; the buyer changes the country in the checkout itself
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [guessed]);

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

  const trial = needsCheckout ? trialText(offer?.trial ?? null) : "";
  let title = up ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;
  let lead = "Nothing to pay, your games stay as they are.";

  if (plan.id === current.id && subscription) {
    title = `Switch to ${interval === "year" ? "yearly" : "monthly"}`;
    lead = `${current.name} stays. From ${ends} you pay ${priceText(plan.id, interval, offers)} ${everyText(interval)}.`;
  } else if (needsCheckout && trial) {
    lead = `Free ${trial}, then ${priceText(plan.id, interval, offers)} ${everyText(interval)}. Cancel any time before and nothing is charged.`;
  } else if (needsCheckout) {
    lead = `${priceText(plan.id, interval, offers)} today, then ${everyText(interval)} on the same day. Cancel any time.`;
  } else if (subscription && free) {
    title = "Cancel your subscription";
    lead = `You keep ${planName(held)} until ${ends}, then your account moves to Solo. Nothing is charged after that.`;
  } else if (subscription && up) {
    lead = `You pay the difference for the rest of this period now, then ${priceText(plan.id, interval, offers)} ${everyText(interval)}.`;
  } else if (subscription) {
    lead = `You keep ${planName(held)} until ${ends}. ${plan.name} starts then at ${priceText(plan.id, interval, offers)} ${everyText(interval)}.`;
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
                !opened && !problem && <p className={`${styles.fine} ${styles.spaced}`}>Getting the payment ready...</p>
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
            {!free && (trial || interval === "year") && <s className={styles.struck}>{trial ? priceText(plan.id, interval, offers) : twelveMonthsText(plan.id, offers)}</s>}
            {free ? plan.price : trial ? money(0, offer?.currency) : priceText(plan.id, interval, offers)}
            <span>{free ? plan.note : trial ? `${trial}, then ${everyText(interval)}` : everyText(interval)}</span>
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

          {/* Paddle counts the tax of the country, its totals replace the price of the plan once the checkout has them */}
          <dl className={styles.total}>
            {needsCheckout && totals && totals.today.tax > 0 && (
              <div>
                <dt>Tax</dt>
                <dd>{money(totals.today.tax, totals.currency)}</dd>
              </div>
            )}
            <div>
              <dt>Today</dt>
              <dd>
                {needsCheckout
                  ? totals
                    ? money(totals.today.total, totals.currency)
                    : trial
                      ? money(0, offer?.currency)
                      : priceText(plan.id, interval, offers)
                  : subscription && up
                    ? "The difference"
                    : "$0"}
              </dd>
            </div>
            <div>
              <dt>{trial ? `After the trial, every ${interval}` : interval === "year" ? "Every year" : "Every month"}</dt>
              <dd>{needsCheckout && totals?.recurring ? money(totals.recurring.total, totals.currency) : free ? money(price) : priceText(plan.id, interval, offers)}</dd>
            </div>
          </dl>
        </aside>
      </div>
    </div>
  );
}
