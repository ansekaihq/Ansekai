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

// Use above the credit of a plan, charged every week and before a cancel; months says how much of it belongs to each month
export type UsageCharge = {
  at: string;
  cents: number;
  status: "charged" | "waiting" | "failed" | "uncollectible" | "unsure"; // Unsure: on its way to Paddle, or without an answer yet
  reason: "week" | "cancel" | "end";
  months: Record<string, number>;
  refundedCents: number; // Refunds and chargebacks of it in Paddle
  fromBalance: boolean; // Paid from the balance, not the card
};

// Where the account stands this month, in cents: its plan pays the credit, above it only what the overage limits allow
export type Overage = {
  credit: number;
  used: number;
  overage: number;
  reached: boolean;
  limit: number; // Of the account, never under the games together
  gamesLimit: number;
  chargeable: boolean; // A paid subscription runs, without one the limits allow nothing
  byBalance?: boolean; // No subscription at all: the balance pays what is above the plan, also above one that was given
  unpaid: number; // Charges the card refused and chargebacks, nothing above the plan on a card while there is one
  takenBack: number; // The part of it that went back through the bank, a card can't pay that again
  asking: boolean; // Paddle didn't answer a charge of it yet
  games: { id: string; name: string; limit: number }[];
};

export function centsText(cents: number) {
  return money(cents / 100);
}

// Dollars typed in a field, to cents: empty is nothing, a cent is the smallest step
export function centsOf(text: string) {
  const value = Number(text.trim() === "" ? "0" : text.replace(",", "."));

  return Number.isFinite(value) && value >= 0 && value <= 100000 ? Math.round(value * 100) : null;
}

// What the checkout says while payments are off and the admin wrote nothing, {plan} is the name of the plan
export const pausedNote = "Online purchases are paused for now. Contact us and we will set up {plan} for your account.";

export type Billing =
  | { enabled: false; note?: string } // The note the admin wrote for the checkout, empty or missing keeps the text of the panel
  | {
      enabled: true;
      environment: "sandbox" | "production";
      clientToken: string;
      intervals: Partial<Record<PlanId, Interval[]>>;
      offers: Offers | null; // Null while Paddle couldn't be reached, the prices of the site show then
      subscription: Subscription | null;
      otherSubscriptions: Subscription[]; // Next to the first one, like from two checkouts that were open at once
      charges: UsageCharge[];
      overage: Overage;
      balance: Balance;
    };

// Money paid ahead, Solo games spend it on regions above their plan
export type Balance = {
  cents: number; // Under zero once use went past it
  stopRegionsCents: number; // Solo: regions above the free ones take no new rooms once it is down to this
  stopGameCents: number; // Solo: the game takes nothing new once it is down to this, what runs ends with the rest
  amounts: number[]; // The amounts offered to pick
  minCents: number; // Any amount between these can be typed
  maxCents: number;
  topups: { at: string; cents: number; refundedCents: number }[];
  gifts?: { at: string; cents: number }[]; // Given by the admin, nobody paid for it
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
