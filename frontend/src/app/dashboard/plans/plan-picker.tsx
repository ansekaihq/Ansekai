import Link from "next/link";

import { plans, type PlanId } from "@/lib/site-data";

import styles from "./plans.module.css";

type PlanPickerProps = {
  current: PlanId;
};

// Every change goes through the payment page, a plan never changes with one click
export function PlanPicker({ current }: PlanPickerProps) {
  const currentIndex = plans.findIndex((plan) => plan.id === current);

  return (
    <>
      <ul className={styles.plans}>
        {plans.map((plan, index) => {
          const active = plan.id === current;
          const label = active ? "Your plan" : index > currentIndex ? `Upgrade to ${plan.name}` : `Move to ${plan.name}`;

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

              {active ? (
                <span className={`${styles.choose} ${styles.chosen}`}>{label}</span>
              ) : (
                <Link className={`${styles.choose} ${index > currentIndex ? styles.up : ""}`} href={`/dashboard/plans/checkout?${new URLSearchParams({ plan: plan.id })}`}>
                  {label}
                </Link>
              )}
            </li>
          );
        })}
      </ul>

      <p className={styles.billing}>A plan that costs more is paid for on the next page. Usage above the plan is billed at the end of the month.</p>
    </>
  );
}
