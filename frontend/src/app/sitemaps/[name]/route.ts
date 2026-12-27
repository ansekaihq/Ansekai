import { legalPaths } from "@/lib/legal";
import { listed } from "@/lib/listing";
import { pages, siteAddress } from "@/lib/pages";
import { worldOf } from "@/lib/pages/worlds";
import { getSite, siteOrigin } from "@/lib/site";
import { escape, sitemapParts, xml, type SitemapPart } from "@/lib/sitemaps";

// A part of the sitemap: the landing with its share image and the pages of lib/pages with their pictures, or every legal page in both languages, each pointing at the other
export async function GET(_request: Request, { params }: { params: Promise<{ name: string }> }) {
  const part = (await params).name.replace(/\.xml$/, "") as SitemapPart;
  const [site, origin] = await Promise.all([getSite(), siteOrigin()]);

  if (!sitemapParts.includes(part) || !listed(site)) {
    return new Response("Not found\n", { status: 404, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });
  }

  const head = `<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:xhtml="http://www.w3.org/1999/xhtml" xmlns:image="http://www.google.com/schemas/sitemap-image/1.1">`;

  if (part === "pages") {
    const page = [
      "  <url>",
      `    <loc>${escape(`${origin}/`)}</loc>`,
      "    <changefreq>weekly</changefreq>",
      "    <priority>1.0</priority>",
      `    <image:image><image:loc>${escape(`${origin}/share-image`)}</image:loc></image:image>`,
      "  </url>",
    ];

    // On another address they are copies whose canonical leads to ansekai.dev, a sitemap lists only the pages of its own site
    const written = origin === siteAddress ? pages : [];
    const entries = written.map((entry) => {
      const { scene, choices, view } = worldOf(entry.path);
      const pictures = [scene, ...(choices ? [choices.ours, ...choices.theirs] : []).map(({ file }) => file), ...(view ? [view.file] : [])];

      return [
        "  <url>",
        `    <loc>${escape(`${siteAddress}${entry.path}`)}</loc>`,
        `    <lastmod>${entry.updated}</lastmod>`,
        ...pictures.map((file) => `    <image:image><image:loc>${escape(`${siteAddress}/worlds/${file}.webp`)}</image:loc></image:image>`),
        "  </url>",
      ].join("\n");
    });

    return xml(`${head}\n${[...page, ...entries].join("\n")}\n</urlset>`);
  }

  // The language of the site has the plain address, the other one ?lang=
  const other = site.language === "tr" ? "en" : "tr";
  const entries = Object.values(legalPaths).flatMap((path) => {
    const versions = { [site.language]: `${origin}${path}`, [other]: `${origin}${path}?lang=${other}` };
    const links = Object.entries(versions)
      .map(([language, url]) => `    <xhtml:link rel="alternate" hreflang="${language}" href="${escape(url)}"/>`)
      .concat(`    <xhtml:link rel="alternate" hreflang="x-default" href="${escape(versions[site.language])}"/>`);

    return Object.values(versions).map((url) => ["  <url>", `    <loc>${escape(url)}</loc>`, ...links, "    <changefreq>yearly</changefreq>", "    <priority>0.3</priority>", "  </url>"].join("\n"));
  });

  return xml(`${head}\n${entries.join("\n")}\n</urlset>`);
}
