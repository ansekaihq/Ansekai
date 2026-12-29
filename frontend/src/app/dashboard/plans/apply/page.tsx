import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getPlanRequest } from "@/lib/auth";
import { byPrice, freePlan, ownPlan } from "@/lib/plans";
import { getSite } from "@/lib/site";

import { ApplyForm } from "./apply-form";

export const metadata: Metadata = {
  title: "Apply for a plan · Ansekai",
};

async function Apply({ searchParams }: { searchParams: Promise<{ plan?: string }> }) {
  const [user, asking, site, { plan: chosen }] = await Promise.all([getCurrentUser(), getPlanRequest(), getSite(), searchParams]);

  if (!user) {
    redirect("/login");
  }

  // A closed form, or an account that has every limit lifted, has nothing to ask for
  if (!asking.open || user.plan === "unlimited") {
    redirect("/dashboard/plans");
  }

  // Only plans above the one the account has, the top plan has nothing to ask for
  const own = ownPlan(user, site.plans);
  const choices = byPrice(site.plans ?? []).filter((plan) => plan.id !== freePlan && plan.cents > own.cents);

  if (choices.length === 0) {
    redirect("/dashboard/plans");
  }

  const plan = choices.find((item) => item.id === chosen) ?? choices[0];

  return <ApplyForm user={user} plan={plan.id} choices={choices.map(({ id, name }) => ({ id, name }))} request={asking.request} />;
}

export default function ApplyPage({ searchParams }: PageProps<"/dashboard/plans/apply">) {
  return (
    <Suspense fallback={null}>
      <Apply searchParams={searchParams as Promise<{ plan?: string }>} />
    </Suspense>
  );
}
