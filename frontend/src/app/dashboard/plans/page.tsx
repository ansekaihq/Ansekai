import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getGames } from "@/lib/auth";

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

  const games = await getGames();

  return <PlanPicker current={user.plan} gameCount={games.length} />;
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
