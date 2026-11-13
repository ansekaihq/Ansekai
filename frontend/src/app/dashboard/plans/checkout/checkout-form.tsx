"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useState, type FormEvent } from "react";

import { Arrow } from "@/components/ui/arrow";
import type { plans } from "@/lib/site-data";

import styles from "../plans.module.css";

type Plan = (typeof plans)[number];

type CheckoutFormProps = {
  plan: Plan;
  current: Plan;
  gameCount: number;
};

function dollarsOf(plan: Plan) {
  return Number(plan.price.replace(/[^0-9.]/g, "")) || 0;
}

// Groups of four, the way it is printed on the card
function cardNumber(text: string) {
  return text
    .replace(/\D/g, "")
    .slice(0, 19)
    .replace(/(\d{4})(?=\d)/g, "$1 ");
}

function expiry(text: string) {
  const digits = text.replace(/\D/g, "").slice(0, 4);

  return digits.length > 2 ? `${digits.slice(0, 2)}/${digits.slice(2)}` : digits;
}

// The check digit of every card, it catches a typo before anything else
function luhn(number: string) {
  const digits = number.replace(/\D/g, "");
  let sum = 0;

  for (let index = 0; index < digits.length; index++) {
    let digit = Number(digits[digits.length - 1 - index]);

    if (index % 2 === 1) {
      digit *= 2;
      digit -= digit > 9 ? 9 : 0;
    }

    sum += digit;
  }

  return digits.length >= 12 && sum % 10 === 0;
}

function expiryInFuture(text: string) {
  const [month, year] = text.split("/").map(Number);

  if (!month || month > 12 || year === undefined || Number.isNaN(year)) {
    return false;
  }

  const now = new Date();
  const ends = new Date(2000 + year, month, 1);

  return ends > now;
}

// The payment page, it only lives in the frontend: nothing typed here leaves the browser until payments are connected
export function CheckoutForm({ plan, current, gameCount }: CheckoutFormProps) {
  const router = useRouter();
  const price = dollarsOf(plan);
  const paid = price > dollarsOf(current);
  const [name, setName] = useState("");
  const [number, setNumber] = useState("");
  const [ends, setEnds] = useState("");
  const [code, setCode] = useState("");
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);

  function pay(event: FormEvent) {
    event.preventDefault();
    setProblem(null);

    if (!luhn(number)) {
      setProblem("This card number isn't right, check it again.");
      return;
    }

    if (!expiryInFuture(ends)) {
      setProblem("The card has run out, or the date isn't right.");
      return;
    }

    if (!/^\d{3,4}$/.test(code)) {
      setProblem("The security code has 3 or 4 digits.");
      return;
    }

    setNotice("Payments aren't connected on this server yet, so nothing was charged and your plan stays the same. The admin of the server can give you this plan.");
  }

  // A cheaper plan has nothing to pay, the server takes it at once
  async function move() {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch("/api/plan", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ plan: plan.id }),
      });

      if (response.ok) {
        router.push("/dashboard");
        router.refresh();
        return;
      }

      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      setProblem(
        body?.error === "too_many_games"
          ? `You have ${gameCount} games, which is more than ${plan.name} allows.`
          : body?.error === "too_much_data"
            ? `Your saved data is bigger than ${plan.name} allows. Free some space first.`
            : "Something went wrong. Try again.",
      );
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  return (
    <>
      <Link className={styles.backLink} href="/dashboard/plans">
        <Arrow />
        All plans
      </Link>

      <h1>{paid ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`}</h1>
      <p className={styles.lead}>{paid ? "Pay once now, then every month on the same day. You can move to a cheaper plan any time." : "Nothing to pay, your games stay as they are."}</p>

      <div className={styles.checkout}>
        <section className={styles.checkoutCard} aria-label="Payment">
          {paid ? (
            <form className={styles.cardForm} onSubmit={pay}>
              <label>
                Name on the card
                <input value={name} required autoComplete="cc-name" onChange={(event) => setName(event.target.value)} />
              </label>
              <label>
                Card number
                <input value={number} required inputMode="numeric" autoComplete="cc-number" placeholder="1234 1234 1234 1234" onChange={(event) => setNumber(cardNumber(event.target.value))} />
              </label>
              <div className={styles.cardRow}>
                <label>
                  Expires
                  <input value={ends} required inputMode="numeric" autoComplete="cc-exp" placeholder="MM/YY" onChange={(event) => setEnds(expiry(event.target.value))} />
                </label>
                <label>
                  Security code
                  <input value={code} required inputMode="numeric" autoComplete="cc-csc" placeholder="CVC" maxLength={4} onChange={(event) => setCode(event.target.value.replace(/\D/g, ""))} />
                </label>
              </div>

              {problem && <p className={styles.error}>{problem}</p>}
              {notice && (
                <p className={styles.payNotice} role="status">
                  {notice}
                </p>
              )}

              <button className="button" type="submit">
                Pay ${price.toFixed(2)}
              </button>
              <p className={styles.secure}>Card details never reach this server, a payment provider will take them once payments are connected.</p>
            </form>
          ) : (
            <div className={styles.cardForm}>
              <p>
                You leave {current.name} and keep everything that fits in {plan.name}. Games over its limits stay, but you can&apos;t add more until they fit.
              </p>
              {problem && <p className={styles.error}>{problem}</p>}
              <button className="button" type="button" disabled={pending} onClick={() => void move()}>
                {pending ? "One moment..." : `Move to ${plan.name}`}
              </button>
            </div>
          )}
        </section>

        <aside className={styles.summary} aria-label="Order summary">
          <small>Order</small>
          <h2>{plan.name}</h2>
          <ul className={styles.perks}>
            {plan.perks.map((perk) => (
              <li key={perk}>{perk}</li>
            ))}
          </ul>
          <dl className={styles.total}>
            <div>
              <dt>Now on</dt>
              <dd>
                {current.name}, {current.price}
              </dd>
            </div>
            <div>
              <dt>Today</dt>
              <dd>${paid ? price.toFixed(2) : "0.00"}</dd>
            </div>
            <div>
              <dt>Every month</dt>
              <dd>${price.toFixed(2)}</dd>
            </div>
          </dl>
        </aside>
      </div>
    </>
  );
}
