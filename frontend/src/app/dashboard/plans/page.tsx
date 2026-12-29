import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getBilling, getCurrentUser, getJams } from "@/lib/auth";
import { ownPlan } from "@/lib/plans";
import { getSite } from "@/lib/site";

import { PlanPicker } from "./plan-picker";
import styles from "./plans.module.css";
import { SubscriptionCard } from "./subscription-card";

export const metadata: Metadata = {
  title: "Plan · Ansekai",
};

async function Plans() {
  const [user, billing, site] = await Promise.all([getCurrentUser(), getBilling(), getSite()]);

  if (!user) {
    redirect("/login");
  }

  // Nothing to buy on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  const sold = site.plans ?? [];
  const own = ownPlan(user, sold);
  const subscription = billing.enabled ? billing.subscription : null;

  return (
    <>
      {billing.enabled && <SubscriptionCard subscription={subscription} others={billing.otherSubscriptions} charges={billing.charges} plans={[own, ...sold]} />}
      <PlanPicker
        plans={sold}
        own={own}
        credit={billing.enabled ? billing.overage.credit : null}
        subscription={subscription}
        intervals={billing.enabled ? billing.intervals : null}
        offers={billing.enabled ? billing.offers : null}
        mails={site.readyMail === true}
        custom={user.custom ?? null}
      />
    </>
  );
}

// Only while there is a jam to join, it gives a game more without a payment. Who is in one finds the way back to all of them here
async function JamLine() {
  const [answer, user] = await Promise.all([getJams(), getCurrentUser()]);

  // A plan without a game limit has more than any jam gives
  if (!user?.custom && (user?.gameLimit === null || !answer?.jams.some((jam) => jam.state === "open"))) {
    return null;
  }

  return (
    <p className={styles.jam}>
      {user?.custom ? "Every game jam you join gives you one more game." : "Are you in a game jam? It gives you one more game with higher limits, for free until it ends."} <Link href="/dashboard/jams">See the jams</Link>
    </p>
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
      <Suspense fallback={null}>
        <JamLine />
      </Suspense>
    </div>
  );
}
