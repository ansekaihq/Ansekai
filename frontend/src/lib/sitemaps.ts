// Sitemaps written by hand: the index and its parts, Next only makes flat ones
export function xml(body: string): Response {
  return new Response(`<?xml version="1.0" encoding="UTF-8"?>\n${body}\n`, {
    headers: { "Content-Type": "application/xml; charset=utf-8", "Cache-Control": "public, max-age=60" },
  });
}

export function escape(text: string): string {
  return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
}

// The parts of the sitemap of the site, the index names each of them
export const sitemapParts = ["pages", "jams", "legal"] as const;
export type SitemapPart = (typeof sitemapParts)[number];
