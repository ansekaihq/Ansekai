"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import { plans, type PlanId } from "@/lib/site-data";

import styles from "./plans.module.css";

type PlanPickerProps = {
  current: PlanId;
  gameCount: number;
};

const defaultError = "Something went wrong. Try again.";

export function PlanPicker({ current, gameCount }: PlanPickerProps) {
  const router = useRouter();
  const [pending, setPending] = useState<PlanId | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  const currentIndex = plans.findIndex((plan) => plan.id === current);

  async function choose(id: PlanId, name: string) {
    setPending(id);
    setNotice(null);
    setError(null);

    try {
      const response = await fetch("/api/plan", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ plan: id }),
      });

      if (response.ok) {
        setNotice(`You're on ${name} now.`);
        router.refresh();
      } else {
        const body = (await response.json().catch(() => null)) as { error?: string } | null;

        if (body?.error === "too_much_data") {
          setError(`Your saved data is bigger than ${name} allows. Free some space first.`);
        } else {
          setError(body?.error === "too_many_games" ? `You have ${gameCount} games, which is more than ${name} allows.` : defaultError);
        }
      }
    } catch {
      setError("Can't reach the server. Check your connection.");
    }

    setPending(null);
  }

  return (
    <>
      <p className={styles.message} role="status">
        {notice && <span className={styles.notice}>{notice}</span>}
        {error && <span className={styles.error}>{error}</span>}
      </p>

      <ul className={styles.plans}>
        {plans.map((plan, index) => {
          const active = plan.id === current;

          return (
            <li key={plan.id} className={`${styles.plan} ${active ? styles.active : ""}`}>
              <h2>
                {plan.name}
                {active && <span>Current plan</span>}
              </h2>
              <p className={styles.price}>{plan.price}</p>
              <p className={styles.note}>{plan.note}</p>

              <ul className={styles.perks}>
                {plan.perks.map((perk) => (
                  <li key={perk}>{perk}</li>
                ))}
              </ul>

              <button
                className={`${styles.choose} ${index > currentIndex ? styles.up : ""}`}
                type="button"
                disabled={active || pending !== null}
                onClick={() => choose(plan.id, plan.name)}
              >
                {pending === plan.id ? "One moment..." : active ? "Your plan" : index > currentIndex ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`}
              </button>
            </li>
          );
        })}
      </ul>

      <p className={styles.billing}>Billing isn&apos;t connected yet, so plan changes are free and apply right away.</p>
    </>
  );
}
