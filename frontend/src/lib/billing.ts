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

// What Paddle sells a plan for now, read from Paddle by the backend: the site never tells another price than the checkout
export type Offer = { cents: number; currency: string; trial: { interval: "day" | "week" | "month" | "year"; frequency: number } | null };

export type Offers = Partial<Record<PlanId, Partial<Record<Interval, Offer>>>>;

export type UsageCharge = { month: string; cents: number; status: "charged" | "carried" | "waiting" | "failed" | "uncollectible" | "moved" };

export type Billing =
  | { enabled: false }
  | {
      enabled: true;
      environment: "sandbox" | "production";
      clientToken: string;
      intervals: Partial<Record<PlanId, Interval[]>>;
      offers: Offers | null; // Null while Paddle couldn't be reached, the prices of the site show then
      subscription: Subscription | null;
      charges: UsageCharge[];
    };

// A year costs ten months, two months come free
export const monthsInYear = 10;

export function dollarsOf(plan: PlanId, interval: Interval = "month") {
  const monthly = Number(plans.find((item) => item.id === plan)?.price.replace(/[^0-9.]/g, "")) || 0;

  return interval === "year" ? monthly * monthsInYear : monthly;
}

export function money(amount: number, currency = "USD") {
  return new Intl.NumberFormat("en-US", { style: "currency", currency, minimumFractionDigits: amount % 1 === 0 ? 0 : 2 }).format(amount);
}

// The price of Paddle when it is known, the one of the site before that
export function priceText(plan: PlanId, interval: Interval, offers?: Offers | null) {
  const offer = offers?.[plan]?.[interval];

  return offer ? money(offer.cents / 100, offer.currency) : `$${dollarsOf(plan, interval).toLocaleString("en-US")}`;
}

// What a year would cost month by month, struck through beside the price of the year
export function twelveMonthsText(plan: PlanId, offers?: Offers | null) {
  const monthly = offers?.[plan]?.month;

  return monthly ? money((monthly.cents * 12) / 100, monthly.currency) : money(dollarsOf(plan, "month") * 12);
}

// How long a trial lasts: for 14 days, for 1 month
export function trialText(trial: Offer["trial"]) {
  if (!trial) {
    return "";
  }

  return `for ${trial.frequency} ${trial.interval}${trial.frequency === 1 ? "" : "s"}`;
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
