import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getBilling, getCurrentUser } from "@/lib/auth";

import { PlanPicker } from "./plan-picker";
import styles from "./plans.module.css";
import { BalanceCard } from "./balance-card";
import { SubscriptionCard } from "./subscription-card";

export const metadata: Metadata = {
  title: "Plan · Ansekai",
};

async function Plans() {
  const [user, billing] = await Promise.all([getCurrentUser(), getBilling()]);

  if (!user) {
    redirect("/login");
  }

  // Nothing to buy on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  const subscription = billing.enabled ? billing.subscription : null;
  const yearly = billing.enabled && Object.values(billing.intervals).some((intervals) => intervals?.includes("year"));

  return (
    <>
      {billing.enabled && <SubscriptionCard subscription={subscription} charges={billing.charges} offers={billing.offers} />}
      {billing.enabled && (
        <BalanceCard balance={billing.balance} overage={billing.overage} solo={user.plan === "solo"} environment={billing.environment} clientToken={billing.clientToken} />
      )}
      <PlanPicker current={user.plan} subscription={subscription} yearly={yearly} offers={billing.enabled ? billing.offers : null} />
    </>
  );
}

export default function PlansPage() {
  return (
    <div className={styles.page}>
      <h1>Choose your plan</h1>
      <p className={styles.lead}>Move up when your players do. Your games stay as they are.</p>

      <Suspense fallback={null}>
        <Plans />
      </Suspense>
    </div>
  );
}
