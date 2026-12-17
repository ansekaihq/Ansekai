import type { Interval, Offers } from "@/lib/billing";
import { landingContent } from "@/lib/landing";
import { plans, type PlanId } from "@/lib/site-data";
import { backendHeaders, backendUrl, type Site } from "@/lib/site-fetch";

// What Paddle sells for, read from the backend; the landing keeps the prices of the admin while payments are off
export type PublicOffers = { enabled: false } | { enabled: true; intervals: Partial<Record<PlanId, Interval[]>>; offers: Offers | null };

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
export function monthlyPrice(plan: PlanId, offers: PublicOffers | null): { amount: number; currency: string } {
  const offer = offers?.enabled ? offers.offers?.[plan]?.month : undefined;

  if (offer) {
    return { amount: offer.cents / 100, currency: offer.currency };
  }

  return { amount: Number(plans.find((item) => item.id === plan)?.price.replace(/[^0-9.]/g, "")) || 0, currency: "USD" };
}
