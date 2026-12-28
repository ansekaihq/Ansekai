import { sceneOf, scenePicture } from "@/lib/jam-scenes";
import { jamPage } from "@/lib/jams";
import { legalPaths } from "@/lib/legal";
import { listed } from "@/lib/listing";
import { pages, siteAddress } from "@/lib/pages";
import { worldOf } from "@/lib/pages/worlds";
import { getSite, siteOrigin } from "@/lib/site";
import { fetchShownJams } from "@/lib/site-fetch";
import { escape, sitemapParts, xml, type SitemapPart } from "@/lib/sitemaps";

function missing() {
  return new Response("Not found\n", { status: 404, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });
}

// A part of the sitemap: the landing with its share image and the pages of lib/pages with their pictures, the game jams the landing names,
// or every legal page in both languages, each pointing at the other
export async function GET(request: Request, { params }: { params: Promise<{ name: string }> }) {
  const part = (await params).name.replace(/\.xml$/, "") as SitemapPart;
  const [site, origin] = await Promise.all([getSite(), siteOrigin()]);

  if (!sitemapParts.includes(part) || !listed(site)) {
    return missing();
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

  // A jam comes in once the admin puts it on the landing, and leaves with its end. Its address stands here without the code
  if (part === "jams") {
    const shown = await fetchShownJams(request.headers.get("x-ansekai-client"));

    if (!shown || shown.jams.length === 0) {
      return missing();
    }

    const entries = shown.jams.map((jam) =>
      [
        "  <url>",
        `    <loc>${escape(`${origin}${jamPage(jam.slug)}`)}</loc>`,
        "    <changefreq>daily</changefreq>",
        "    <priority>0.8</priority>",
        `    <image:image><image:loc>${escape(`${origin}${scenePicture(sceneOf(jam))}`)}</image:loc></image:image>`,
        "  </url>",
      ].join("\n"),
    );

    return xml(`${head}\n${entries.join("\n")}\n</urlset>`);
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
