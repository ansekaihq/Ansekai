import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser } from "@/lib/auth";

import { PlanPicker } from "./plan-picker";
import styles from "./plans.module.css";

export const metadata: Metadata = {
  title: "Plan · Anteiku",
};

async function Plans() {
  const user = await getCurrentUser();

  if (!user) {
    redirect("/login");
  }

  // Nothing to buy on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  return <PlanPicker current={user.plan} />;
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
