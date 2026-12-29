import type { Intervals, Offers } from "@/lib/billing";
import { landingContent } from "@/lib/landing";
import { byPrice, freePlan, type Plan } from "@/lib/plans";
import { backendHeaders, backendUrl, type Site } from "@/lib/site-fetch";

// What Paddle sells for, read from the backend; the landing keeps the prices of the admin while payments are off
export type PublicOffers = { enabled: false } | { enabled: true; intervals: Intervals; offers: Offers | null };

// The visitor goes along: a site that isn't public answers only this machine
export async function publicOffers(client: string | null): Promise<PublicOffers | null> {
  try {
    const response = await fetch(`${backendUrl}/api/billing/offers`, { headers: backendHeaders(client), cache: "no-store" });

    return response.ok ? ((await response.json()) as PublicOffers) : null;
  } catch {
    return null;
  }
}

// Search engines and models see the site only when it is public, has its landing and the admin left it listed
export function listed(site: Site): boolean {
  return Boolean(site.public && site.landing && landingContent(site.language, site.content).seo.visible);
}

// The price of a plan a month in dollars, what Paddle sells it for when payments are on
export function monthlyPrice(plan: Pick<Plan, "id" | "cents">, offers: PublicOffers | null): { amount: number; currency: string } {
  const offer = offers?.enabled ? offers.offers?.[plan.id]?.month : undefined;

  return offer ? { amount: offer.cents / 100, currency: offer.currency } : { amount: plan.cents / 100, currency: "USD" };
}

// The plans a visitor can have, the cheapest first: while payments are on a paid one without a code of Paddle would lead nowhere. The landing, the data for search engines and llms.txt all show these
export function plansOnShow(site: Site, offers: PublicOffers | null): Plan[] {
  return byPrice(site.plans ?? []).filter((plan) => plan.id === freePlan || !offers?.enabled || Boolean(offers.intervals[plan.id]?.length));
}
