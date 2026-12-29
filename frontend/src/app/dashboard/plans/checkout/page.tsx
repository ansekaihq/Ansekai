import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getBilling, getCurrentUser, getGames, getPlanRequest } from "@/lib/auth";
import { buyable, type Interval } from "@/lib/billing";
import { ownPlan, planName } from "@/lib/plans";
import { getSite } from "@/lib/site";

import { CheckoutForm } from "./checkout-form";

export const metadata: Metadata = {
  title: "Checkout · Ansekai",
};

async function Checkout({ searchParams }: { searchParams: Promise<{ plan?: string; interval?: string }> }) {
  const [user, billing, site, { plan: chosen, interval: asked }] = await Promise.all([getCurrentUser(), getBilling(), getSite(), searchParams]);

  if (!user) {
    redirect("/login");
  }

  const sold = site.plans ?? [];
  const plan = sold.find((item) => item.id === chosen);
  const own = ownPlan(user, sold);
  const interval: Interval = asked === "year" ? "year" : "month";
  // A running subscription keeps its plan and interval: it is canceled on the plans page and another one bought after it ended
  const subscribed = billing.enabled && billing.subscription !== null;

  // Nothing to buy: no plans on this server, an unknown plan, the plan the account has, a subscription that runs, or a year Paddle doesn't sell
  if (!plan || user.plan === "unlimited" || plan.id === own.id || subscribed || !buyable(plan, interval, billing.enabled ? billing.intervals : null)) {
    redirect(user.plan === "unlimited" ? "/dashboard" : "/dashboard/plans");
  }

  const [games, asking] = await Promise.all([getGames(), getPlanRequest()]);

  const askedFor = asking.request ? planName([own, ...sold], asking.request.plan) : "";

  return <CheckoutForm plan={plan} interval={interval} current={own} gameCount={games.length} billing={billing} asking={asking} askedFor={askedFor} />;
}

export default function CheckoutPage({ searchParams }: PageProps<"/dashboard/plans/checkout">) {
  return (
    <Suspense fallback={null}>
      <Checkout searchParams={searchParams as Promise<{ plan?: string; interval?: string }>} />
    </Suspense>
  );
}
