import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getBilling, getCurrentUser, getGames, getPlanRequest } from "@/lib/auth";
import type { Interval } from "@/lib/billing";
import { plans } from "@/lib/site-data";

import { CheckoutForm } from "./checkout-form";

export const metadata: Metadata = {
  title: "Checkout · Ansekai",
};

async function Checkout({ searchParams }: { searchParams: Promise<{ plan?: string; interval?: string }> }) {
  const [user, billing, { plan: chosen, interval: asked }] = await Promise.all([getCurrentUser(), getBilling(), searchParams]);

  if (!user) {
    redirect("/login");
  }

  const plan = plans.find((item) => item.id === chosen);
  const current = plans.find((item) => item.id === user.plan);
  const interval: Interval = asked === "year" ? "year" : "month";
  // A running subscription keeps its plan and interval: it is canceled on the plans page and another one bought after it ended
  const subscribed = billing.enabled && billing.subscription !== null;

  // Nothing to buy: no plans on this server, an unknown plan, the plan the account has, a subscription that runs, or a year Paddle doesn't sell
  if (!plan || !current || plan.id === current.id || subscribed || (billing.enabled && plan.id !== "solo" && !billing.intervals[plan.id]?.includes(interval))) {
    redirect(user.plan === "unlimited" ? "/dashboard" : "/dashboard/plans");
  }

  const [games, asking] = await Promise.all([getGames(), getPlanRequest()]);

  return <CheckoutForm plan={plan} interval={interval} current={current} gameCount={games.length} billing={billing} asking={asking} />;
}

export default function CheckoutPage({ searchParams }: PageProps<"/dashboard/plans/checkout">) {
  return (
    <Suspense fallback={null}>
      <Checkout searchParams={searchParams as Promise<{ plan?: string; interval?: string }>} />
    </Suspense>
  );
}
