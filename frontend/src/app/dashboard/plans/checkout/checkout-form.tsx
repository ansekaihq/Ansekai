"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, useSyncExternalStore, type ChangeEvent } from "react";

import { LegalLinks } from "@/components/legal/legal-links";
import { Arrow } from "@/components/ui/arrow";
import type { PlanRequest } from "@/lib/auth";
import { dollarsOf, everyText, pausedNote, money, priceText, trialText, twelveMonthsText, type Billing, type Interval } from "@/lib/billing";
import { guessCountry } from "@/lib/countries";
import { loadPaddle, onPaddleEvent, type CheckoutTotals } from "@/lib/paddle";
import { pictureAlt, plans, planStats } from "@/lib/site-data";

import styles from "./checkout.module.css";

type Plan = (typeof plans)[number];

type CheckoutFormProps = {
  plan: Plan;
  interval: Interval;
  current: Plan;
  gameCount: number;
  billing: Billing;
  asking: { open: boolean; request: PlanRequest | null }; // The form that asks the admin for the plan instead of paying
};

const frame = "paddle-checkout";

// The language of the browser never changes under the page, nothing to listen to
const subscribeNever = () => () => {};

const legalNames = { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" };

// The payment page of an account without a subscription: a paid plan opens the checkout of Paddle in the page, a cheaper one is taken at once
export function CheckoutForm({ plan, interval, current, gameCount, billing, asking }: CheckoutFormProps) {
  const router = useRouter();
  const free = plan.id === "solo";
  const up = dollarsOf(plan.id) > dollarsOf(current.id);
  const offers = billing.enabled ? billing.offers : null;
  const offer = offers?.[plan.id]?.[interval] ?? null;
  const [pending, setPending] = useState(false);
  const [opened, setOpened] = useState(false);
  const [paid, setPaid] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [accepted, setAccepted] = useState(false); // The box of the terms and the refund policy, the checkout opens once it is ticked
  // The country guessed from the language of the browser comes picked in the checkout, the buyer changes it there; nothing on the server
  const guessed = useSyncExternalStore(subscribeNever, guessCountry, () => "");
  const [totals, setTotals] = useState<{ currency: string; today: CheckoutTotals; recurring: CheckoutTotals | null } | null>(null);
  const waiting = useRef(false);
  const buyer = useRef<{ customerId: string; priceId: string; userId: string; proof: string } | null>(null);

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
      const answer = (await response.json().catch(() => ({}))) as { error?: string; message?: string; customerId?: string; priceId?: string; userId?: string; proof?: string };

      if (!response.ok) {
        setProblem(
          answer.error === "too_many_games"
              ? `You have ${gameCount} games, which is more than ${plan.name} allows.`
              : answer.error === "too_much_data"
                ? `Your saved data is bigger than ${plan.name} allows. Free some space first.`
                : answer.error === "already_subscribed"
                  ? "Your account has a subscription already. Cancel it on the plans page and pick a new plan once it ends."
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
      const answer = await send("/api/billing/checkout", { plan: plan.id, interval, acceptTerms: true });

      if (!answer?.customerId || !answer.priceId || !answer.userId) {
        return;
      }

      buyer.current = { customerId: answer.customerId, priceId: answer.priceId, userId: answer.userId, proof: answer.proof ?? "" };
    }

    try {
      const paddle = await loadPaddle(billing.environment, billing.clientToken);

      paddle.Checkout.open({
        items: [{ priceId: buyer.current.priceId, quantity: 1 }],
        customer: { id: buyer.current.customerId, address: { countryCode } },
        // The webhook takes a new subscription only with this proof, the server made it for this customer and this account
        customData: { user_id: buyer.current.userId, proof: buyer.current.proof },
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

  // Ticking the box opens the checkout at once, with the country guessed from the language of the browser; the backend keeps the acceptance
  function accept(event: ChangeEvent<HTMLInputElement>) {
    setAccepted(event.target.checked);

    if (event.target.checked && !opened && !pending) {
      void openCheckout(guessed || "US");
    }
  }

  // Nothing to pay: the server takes a cheaper plan at once
  async function confirm() {
    const answer = await send("/api/plan", { plan: plan.id });

    if (answer) {
      router.push("/dashboard");
      router.refresh();
    }
  }

  const price = free ? 0 : dollarsOf(plan.id, interval);
  const before = planStats[current.id];
  const after = planStats[plan.id];
  const needsCheckout = !free;

  const trial = needsCheckout ? trialText(offer?.trial ?? null) : "";
  const title = up ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;
  let lead = "Nothing to pay, your games stay as they are.";

  if (needsCheckout && trial) {
    lead = `Free ${trial}, then ${priceText(plan.id, interval, offers)} ${everyText(interval)}. Cancel any time before and nothing is charged.`;
  } else if (needsCheckout) {
    lead = `${priceText(plan.id, interval, offers)} today, then ${everyText(interval)} on the same day. Cancel any time.`;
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

          {needsCheckout && asking.request?.status === "pending" ? (
            <p className={`${styles.notice} ${styles.spaced}`} role="status">
              Your request for {plans.find((item) => item.id === asking.request?.plan)?.name ?? plan.name} is being reviewed. We&apos;ll email you once it&apos;s decided.
            </p>
          ) : needsCheckout && !billing.enabled ? (
            <>
              <p className={`${styles.notice} ${styles.spaced}`} role="status">
                {(billing.note?.trim() || pausedNote).replaceAll("{plan}", plan.name)}
              </p>
              {asking.open && up && (
                <Link className={`${styles.pay} ${styles.spaced}`} href={`/dashboard/plans/apply?plan=${plan.id}`}>
                  Apply for {plan.name}
                  <Arrow to="right" />
                </Link>
              )}
            </>
          ) : needsCheckout ? (
            <div className={styles.form}>
              {paid ? (
                <p className={`${styles.notice} ${styles.spaced}`} role="status">
                  Payment received. Turning on {plan.name} for your account...
                </p>
              ) : (
                <>
                  <label className={`${styles.accept} ${styles.spaced}`}>
                    <input type="checkbox" checked={accepted} disabled={opened} onChange={accept} />
                    <span>
                      <LegalLinks text="I have read and accept the {terms}, the {refunds} and the {privacy}." names={legalNames} />
                    </span>
                  </label>
                  {accepted && !opened && !problem && <p className={styles.fine}>Getting the payment ready...</p>}
                </>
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
              <p className={styles.plain}>
                You leave {current.name} and keep everything that fits in {plan.name}. If your games or saves are bigger than {plan.name} allows, free some room first.
              </p>
              {problem && (
                <p className={styles.problem} role="alert">
                  {problem}
                </p>
              )}
              <button className={`${styles.pay} ${styles.spaced}`} type="button" disabled={pending} onClick={() => void confirm()}>
                {pending ? "One moment..." : `Move to ${plan.name}`}
              </button>
            </div>
          )}

          {needsCheckout && billing.enabled && asking.open && up && asking.request?.status !== "pending" && (
            <Link className={styles.apply} href={`/dashboard/plans/apply?plan=${plan.id}`}>
              Can&apos;t pay online? Apply for {plan.name} instead
            </Link>
          )}
        </section>

        <aside className={styles.summary} aria-label="Order">
          <Image className={styles.hero} src="/characters/mage.webp" width={720} height={900} alt={pictureAlt.en.mage} priority />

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
