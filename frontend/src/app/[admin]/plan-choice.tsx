"use client";

import { Segmented } from "@/components/ui/segmented";
import { Select } from "@/components/ui/select";
import type { Plan } from "@/lib/plans";

const mostPills = 3; // More names than these don't fit beside each other in a dialog

// The plan of a gift: a row of pills, or a list once there are too many
export function PlanChoice({ label, plans, value, onChange }: { label: string; plans: Pick<Plan, "id" | "name">[]; value: string; onChange: (id: string) => void }) {
  return plans.length > mostPills ? (
    <Select label={label} value={value} options={plans.map((plan) => ({ value: plan.id, label: plan.name }))} onChange={onChange} />
  ) : (
    <Segmented label={label} value={value} options={plans.map((plan) => ({ id: plan.id, label: plan.name }))} onChange={onChange} />
  );
}
