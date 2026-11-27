import type { MetadataRoute } from "next";

import { legalPaths } from "@/lib/legal";
import { getSite, siteOrigin } from "@/lib/site";

// The landing and the legal pages are public, the docs live on Ansekai Docs with their own address
export default async function sitemap(): Promise<MetadataRoute.Sitemap> {
  const site = await getSite();
  const origin = await siteOrigin();

  if (!site.public || !site.landing) {
    return [];
  }

  return [{ url: `${origin}/`, changeFrequency: "weekly", priority: 1 }, ...Object.values(legalPaths).map((path) => ({ url: `${origin}${path}`, changeFrequency: "yearly" as const, priority: 0.3 }))];
}
