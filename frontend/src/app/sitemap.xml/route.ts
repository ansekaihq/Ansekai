import { listed } from "@/lib/listing";
import { getSite, siteOrigin } from "@/lib/site";
import { fetchShownJams } from "@/lib/site-fetch";
import { escape, sitemapParts, xml } from "@/lib/sitemaps";

// The index of the sitemap: the pages of the site, the game jams of the landing and the legal pages each in a part of their own
// The docs live on their own address with a sitemap of their own, its robots.txt names it
export async function GET(request: Request) {
  const [site, origin, shown] = await Promise.all([getSite(), siteOrigin(), fetchShownJams(request.headers.get("x-ansekai-client"))]);

  // A part without a page is an error to a search engine, so the jams are only named while there is one
  const filled = sitemapParts.filter((part) => part !== "jams" || (shown && shown.jams.length > 0));
  const parts = listed(site) ? filled.map((part) => `  <sitemap><loc>${escape(`${origin}/sitemaps/${part}.xml`)}</loc></sitemap>`) : [];

  return xml(`<sitemapindex xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n${parts.join("\n")}\n</sitemapindex>`);
}
