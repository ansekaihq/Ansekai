import { listed } from "@/lib/listing";
import { getSite, siteOrigin } from "@/lib/site";
import { escape, sitemapParts, xml } from "@/lib/sitemaps";

// The index of the sitemap: the pages of the site and its legal pages each in a part of their own
// The docs live on their own address with a sitemap of their own, its robots.txt names it
export async function GET() {
  const [site, origin] = await Promise.all([getSite(), siteOrigin()]);
  const parts = listed(site) ? sitemapParts.map((part) => `  <sitemap><loc>${escape(`${origin}/sitemaps/${part}.xml`)}</loc></sitemap>`) : [];

  return xml(`<sitemapindex xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n${parts.join("\n")}\n</sitemapindex>`);
}
