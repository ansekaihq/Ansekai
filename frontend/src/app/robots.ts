import type { MetadataRoute } from "next";

import { landingContent } from "@/lib/landing";
import { getSite, siteOrigin } from "@/lib/site";

// Search engines list the landing and nothing behind a sign in, a private site or one that asked not to be listed gets nothing
export default async function robots(): Promise<MetadataRoute.Robots> {
  const site = await getSite();
  const origin = await siteOrigin();

  if (!site.public || !site.landing || !landingContent(site.language, site.content).seo.visible) {
    return { rules: { userAgent: "*", disallow: "/" } };
  }

  return {
    rules: { userAgent: "*", allow: "/", disallow: ["/api/", "/dashboard", "/login", "/setup", "/pay"] },
    sitemap: `${origin}/sitemap.xml`,
    host: origin,
  };
}
