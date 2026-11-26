import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getBilling, getCurrentUser, getGames } from "@/lib/auth";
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
  const subscription = billing.enabled ? billing.subscription : null;
  const sameAsNow = plan?.id === current?.id && (!subscription || subscription.interval === interval || plan?.id === "solo");

  // Nothing to buy: no plans on this server, an unknown plan, the plan and interval the account has, or a year Paddle doesn't sell
  if (!plan || !current || sameAsNow || (billing.enabled && plan.id !== "solo" && !billing.intervals[plan.id]?.includes(interval))) {
    redirect(user.plan === "unlimited" ? "/dashboard" : "/dashboard/plans");
  }

  const games = await getGames();

  return <CheckoutForm plan={plan} interval={interval} current={current} gameCount={games.length} billing={billing} />;
}

export default function CheckoutPage({ searchParams }: PageProps<"/dashboard/plans/checkout">) {
  return (
    <Suspense fallback={null}>
      <Checkout searchParams={searchParams as Promise<{ plan?: string; interval?: string }>} />
    </Suspense>
  );
}
