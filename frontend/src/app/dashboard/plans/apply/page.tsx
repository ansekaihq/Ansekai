import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getPlanRequest } from "@/lib/auth";
import { dollarsOf } from "@/lib/billing";
import { plans, type PlanId } from "@/lib/site-data";

import { ApplyForm } from "./apply-form";

export const metadata: Metadata = {
  title: "Apply for a plan · Ansekai",
};

async function Apply({ searchParams }: { searchParams: Promise<{ plan?: string }> }) {
  const [user, asking, { plan: chosen }] = await Promise.all([getCurrentUser(), getPlanRequest(), searchParams]);

  if (!user) {
    redirect("/login");
  }

  // A closed form, or an account that has every limit lifted, has nothing to ask for
  if (!asking.open || user.plan === "unlimited") {
    redirect("/dashboard/plans");
  }

  // Only plans above the one the account has, the top plan has nothing to ask for
  const choices = plans.filter((plan) => plan.id !== "solo" && dollarsOf(plan.id) > dollarsOf(user.plan as PlanId));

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
