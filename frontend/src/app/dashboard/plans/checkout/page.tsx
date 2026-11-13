import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getGames } from "@/lib/auth";
import { plans } from "@/lib/site-data";

import styles from "../plans.module.css";
import { CheckoutForm } from "./checkout-form";

export const metadata: Metadata = {
  title: "Checkout · Anteiku",
};

async function Checkout({ searchParams }: { searchParams: Promise<{ plan?: string }> }) {
  const [user, { plan: chosen }] = await Promise.all([getCurrentUser(), searchParams]);

  if (!user) {
    redirect("/login");
  }

  const plan = plans.find((item) => item.id === chosen);
  const current = plans.find((item) => item.id === user.plan);

  // Nothing to buy: no plans on this server, an unknown plan or the one the account has
  if (!plan || !current || plan.id === current.id) {
    redirect(user.plan === "unlimited" ? "/dashboard" : "/dashboard/plans");
  }

  const games = await getGames();

  return <CheckoutForm plan={plan} current={current} gameCount={games.length} />;
}

export default function CheckoutPage({ searchParams }: PageProps<"/dashboard/plans/checkout">) {
  return (
    <div className={styles.page}>
      <Suspense fallback={null}>
        <Checkout searchParams={searchParams as Promise<{ plan?: string }>} />
      </Suspense>
    </div>
  );
}
