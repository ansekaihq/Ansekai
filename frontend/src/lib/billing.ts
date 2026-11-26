import type { PlanId } from "@/lib/site-data";
import { plans } from "@/lib/site-data";

export type Interval = "month" | "year";

// A subscription of Paddle as the backend keeps it, the plan of the account follows it
export type Subscription = {
  id: string;
  status: "active" | "trialing" | "past_due";
  plan: PlanId;
  interval: Interval;
  periodEndsAt: string | null;
  cancelAt: string | null; // A cancel that waits for the end of the period
  paidPlan: PlanId | null; // A dearer plan paid for until paidUntil, after a move to a cheaper one
  paidUntil: string | null;
};

export type UsageCharge = { month: string; cents: number; status: "charged" | "carried" | "waiting" | "failed" | "uncollectible" | "moved" };

export type Billing =
  | { enabled: false }
  | {
      enabled: true;
      environment: "sandbox" | "production";
      clientToken: string;
      intervals: Partial<Record<PlanId, Interval[]>>;
      subscription: Subscription | null;
      charges: UsageCharge[];
    };

// A year costs ten months, two months come free
export const monthsInYear = 10;

export function dollarsOf(plan: PlanId, interval: Interval = "month") {
  const monthly = Number(plans.find((item) => item.id === plan)?.price.replace(/[^0-9.]/g, "")) || 0;

  return interval === "year" ? monthly * monthsInYear : monthly;
}

export function priceText(plan: PlanId, interval: Interval) {
  return `$${dollarsOf(plan, interval).toLocaleString("en-US")}`;
}

export function everyText(interval: Interval) {
  return interval === "year" ? "per year" : "per month";
}

// A date of Paddle as people read it: 12 December 2026
export function dayText(iso: string | null) {
  return iso ? new Date(iso).toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric", timeZone: "UTC" }) : "";
}

export function planName(plan: PlanId | null | undefined) {
  return plans.find((item) => item.id === plan)?.name ?? "";
}
