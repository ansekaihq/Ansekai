import type { MetadataRoute } from "next";

import { getSite, siteOrigin } from "@/lib/site";

// The landing is the one public page, the docs live on Ansekai Docs with their own address
export default async function sitemap(): Promise<MetadataRoute.Sitemap> {
  const site = await getSite();

  return site.public && site.landing ? [{ url: `${await siteOrigin()}/`, changeFrequency: "weekly", priority: 1 }] : [];
}
