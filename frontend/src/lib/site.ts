import "server-only";

import { headers } from "next/headers";

import { fetchPaymentLink, fetchSite, type PaymentLink, type Site } from "@/lib/site-fetch";

export { fallbackSite, fetchSite, type Site } from "@/lib/site-fetch";

// The same for a page, the custom server put the address of the visitor in the request
export async function getSite(): Promise<Site> {
  return fetchSite((await headers()).get("x-ansekai-client"));
}

// A payment link for whoever opened it. The cookie goes along: the owner of the account hears that the payment is theirs
export async function getPaymentLink(id: string): Promise<PaymentLink> {
  const asked = await headers();

  return id ? fetchPaymentLink(id, asked.get("cookie") ?? "", asked.get("x-ansekai-client")) : { state: "gone" };
}

// The address this site was opened on, links that leave the page like a shared card need all of it
export async function siteOrigin(): Promise<string> {
  return originOf(await headers());
}

export function originOf(list: Headers): string {
  const host = list.get("x-forwarded-host") ?? list.get("host") ?? "localhost:3000";
  const local = /^(localhost|127\.|\[::1\]|\d+\.\d+\.\d+\.\d+)/.test(host);

  return `${list.get("x-forwarded-proto") ?? (local ? "http" : "https")}://${host}`;
}
