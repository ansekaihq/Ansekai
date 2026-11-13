"use client";

import Image from "next/image";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useRef, useState, type CSSProperties, type FormEvent, type PointerEvent } from "react";

import { Arrow } from "@/components/ui/arrow";
import { planStats, type plans } from "@/lib/site-data";

import { CardBrand, type Brand } from "./card-brand";
import styles from "./checkout.module.css";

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

// The network of a card from its first digits
function brandOf(number: string): Brand {
  const digits = number.replace(/\D/g, "");

  if (/^4/.test(digits)) {
    return "Visa";
  }

  if (/^(5[1-5]|2[2-7])/.test(digits)) {
    return "Mastercard";
  }

  if (/^3[47]/.test(digits)) {
    return "Amex";
  }

  if (/^9792/.test(digits)) {
    return "Troy";
  }

  return "";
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

  return new Date(2000 + year, month, 1) > new Date();
}

// What is typed shows on the card, the rest stays as dots
function shownNumber(number: string, brand: Brand) {
  const digits = number.replace(/\D/g, "").padEnd(brand === "Amex" ? 15 : 16, "•");

  return digits.replace(/(.{4})(?=.)/g, "$1 ");
}

// The payment page, it only lives in the frontend: nothing typed here leaves the browser until payments are connected
export function CheckoutForm({ plan, current, gameCount }: CheckoutFormProps) {
  const router = useRouter();
  const card = useRef<HTMLDivElement>(null);
  const price = dollarsOf(plan);
  const paid = price > dollarsOf(current);
  const [name, setName] = useState("");
  const [number, setNumber] = useState("");
  const [ends, setEnds] = useState("");
  const [code, setCode] = useState("");
  const [back, setBack] = useState(false);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const brand = brandOf(number);

  // A soft light follows the pointer over the card
  function tilt(event: PointerEvent<HTMLDivElement>) {
    const box = event.currentTarget.getBoundingClientRect();

    card.current?.style.setProperty("--x", `${((event.clientX - box.left) / box.width) * 100}%`);
    card.current?.style.setProperty("--y", `${((event.clientY - box.top) / box.height) * 100}%`);
  }

  function pay(event: FormEvent) {
    event.preventDefault();
    setProblem(null);
    setNotice(null);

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

  const before = planStats[current.id];
  const after = planStats[plan.id];

  return (
    <div className={styles.page}>
      <Link className={styles.back} href="/dashboard/plans">
        <Arrow />
        All plans
      </Link>

      <div className={styles.layout}>
        <section className={styles.main} aria-label={paid ? "Payment" : "Change of plan"}>
          <h1>{paid ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`}</h1>
          <p className={styles.lead}>{paid ? `$${price.toFixed(2)} today, then on the same day every month.` : "Nothing to pay, your games stay as they are."}</p>

          {paid ? (
            <>
              <div className={styles.stage} onPointerMove={tilt}>
                <div ref={card} className={`${styles.card} ${back ? styles.flipped : ""}`} style={{ "--x": "30%", "--y": "20%" } as CSSProperties} aria-hidden="true">
                  <div className={styles.front}>
                    <div className={styles.cardTop}>
                      <span className={styles.chip} />
                      <span className={styles.brand}>
                        <CardBrand brand={brand} onCard />
                      </span>
                    </div>
                    <p className={styles.number}>{shownNumber(number, brand)}</p>
                    <div className={styles.cardBottom}>
                      <span>
                        <small>Card holder</small>
                        <b>{name.trim() || "Your name"}</b>
                      </span>
                      <span>
                        <small>Expires</small>
                        <b>{ends || "MM/YY"}</b>
                      </span>
                    </div>
                  </div>

                  <div className={styles.backSide}>
                    <span className={styles.stripe} />
                    <span className={styles.signature}>
                      <b>{code.padEnd(3, "•")}</b>
                    </span>
                  </div>
                </div>
              </div>

              <form className={styles.form} onSubmit={pay}>
                <label className={styles.field}>
                  <span>Name on the card</span>
                  <input value={name} required autoComplete="cc-name" placeholder="Jane Doe" onChange={(event) => setName(event.target.value)} />
                </label>

                <label className={styles.field}>
                  <span>Card number</span>
                  <span className={styles.withBrand}>
                    <input value={number} required inputMode="numeric" autoComplete="cc-number" placeholder="1234 1234 1234 1234" onChange={(event) => setNumber(cardNumber(event.target.value))} />
                    {brand && (
                      <em>
                        <CardBrand brand={brand} />
                      </em>
                    )}
                  </span>
                </label>

                <div className={styles.pair}>
                  <label className={styles.field}>
                    <span>Expires</span>
                    <input value={ends} required inputMode="numeric" autoComplete="cc-exp" placeholder="MM/YY" onChange={(event) => setEnds(expiry(event.target.value))} />
                  </label>
                  <label className={styles.field}>
                    <span>Security code</span>
                    <input
                      value={code}
                      required
                      inputMode="numeric"
                      autoComplete="cc-csc"
                      placeholder="123"
                      maxLength={4}
                      onFocus={() => setBack(true)}
                      onBlur={() => setBack(false)}
                      onChange={(event) => setCode(event.target.value.replace(/\D/g, ""))}
                    />
                  </label>
                </div>

                {problem && (
                  <p className={styles.problem} role="alert">
                    {problem}
                  </p>
                )}
                {notice && (
                  <p className={styles.notice} role="status">
                    {notice}
                  </p>
                )}

                <button className={styles.pay} type="submit">
                  <svg viewBox="0 0 24 24" aria-hidden="true">
                    <path d="M7 11V8a5 5 0 0110 0v3M5.5 11h13v9h-13z" />
                  </svg>
                  Pay ${price.toFixed(2)}
                </button>
                <p className={styles.fine}>The card goes to the payment provider and never to this server.</p>
              </form>
            </>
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
              <button className={styles.pay} type="button" disabled={pending} onClick={() => void move()}>
                {pending ? "One moment..." : `Move to ${plan.name}`}
              </button>
            </div>
          )}
        </section>

        <aside className={styles.summary} aria-label="Order">
          <Image className={styles.hero} src="/characters/rpg.webp" width={720} height={900} alt="" priority />

          <h2>{plan.name}</h2>
          <p className={styles.price}>
            {plan.price}
            <span>{plan.note}</span>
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
              <dd>${paid ? price.toFixed(2) : "0.00"}</dd>
            </div>
            <div>
              <dt>Every month</dt>
              <dd>${price.toFixed(2)}</dd>
            </div>
          </dl>
        </aside>
      </div>
    </div>
  );
}
