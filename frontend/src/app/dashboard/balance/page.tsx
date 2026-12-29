import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { Notifications } from "@/components/notifications/notifications";
import { getBilling, getCurrentUser } from "@/lib/auth";
import { pausedNote } from "@/lib/billing";
import { freePlan, ownPlan } from "@/lib/plans";

import styles from "./balance.module.css";
import { BalanceView } from "./balance-view";

export const metadata: Metadata = {
  title: "Balance · Ansekai",
};

async function Balance() {
  const [user, billing] = await Promise.all([getCurrentUser(), getBilling()]);

  if (!user) {
    redirect("/login");
  }

  // Nothing is ever paid on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  if (!billing.enabled) {
    return <p className={styles.paused}>{(billing.note?.trim() || pausedNote).replaceAll("{plan}", "a balance")}</p>;
  }

  return (
    <>
      <div className={styles.corner}>
        <Notifications solo={user.plan === freePlan} email={user.email} />
      </div>
      <BalanceView
      balance={billing.balance}
      overage={billing.overage}
      charges={billing.charges.filter((charge) => charge.fromBalance)}
      plan={ownPlan(user)}
      environment={billing.environment}
      clientToken={billing.clientToken}
      />
    </>
  );
}

export default function BalancePage() {
  return (
    <div className={styles.page}>
      <h1>Balance</h1>
      <p className={styles.lead}>Your plan gives credit every month, what you add never expires.</p>

      <Suspense fallback={null}>
        <Balance />
      </Suspense>
    </div>
  );
}
