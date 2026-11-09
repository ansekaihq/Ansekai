import "server-only";

import { headers } from "next/headers";

import { fetchSite, type Site } from "@/lib/site-fetch";

export { fallbackSite, fetchSite, type Site } from "@/lib/site-fetch";

// The same for a page, the custom server put the address of the visitor in the request
export async function getSite(): Promise<Site> {
  return fetchSite((await headers()).get("x-anteiku-client"));
}
