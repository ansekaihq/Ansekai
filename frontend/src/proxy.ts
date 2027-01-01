import { NextResponse, type NextRequest } from "next/server";

import { labelIn } from "@/lib/came-from";
import { isSlug } from "@/lib/jams";
import { listed } from "@/lib/listing";
import { pageGroups, pagePaths } from "@/lib/pages";
import { adminState, fetchJam, fetchSite } from "@/lib/site-fetch";

// A path that no page has, so the visitor gets the usual 404 page with a 404 status
const missing = "/_/missing";

// The first part of every path that has its own page, any other single part could only be the admin side
const pages = new Set(["", "dashboard", "login", "connect", "jam", "setup", "pay", "share-image", "robots.txt", "sitemap.xml", "sitemaps", "llms.txt", "manifest.webmanifest", "terms", "privacy", "refunds"]);

// The pages of the admin side below its home
const adminPages = new Set(["setup", "landing", "docs", "network", "users", "plans", "pre-registrations", "plan-requests", "mail", "jams", "incidents", "operations", "observe", "stats"]);

// Decides before any page renders: setup first, then who may see the site at all
export async function proxy(request: NextRequest) {
  const site = await fetchSite(request.headers.get("x-ansekai-client"));
  const path = request.nextUrl.pathname;

  // A server that isn't set up shows nothing to the internet, this machine goes to the setup
  if (!site.setup) {
    if (!site.local) {
      return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
    }

    return path === "/setup" ? NextResponse.next() : NextResponse.redirect(new URL("/setup", request.url));
  }

  // A node only runs games, there is no page on it for anyone
  if (site.role === "node") {
    return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
  }

  if (path === "/setup") {
    return NextResponse.redirect(new URL("/", request.url));
  }

  if (!site.public && !site.local) {
    return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
  }

  // The label of a link goes along, see lib/came-from
  if (path === "/" && !site.landing) {
    const from = labelIn(request.url);

    return NextResponse.redirect(new URL(from ? `/login?from=${from}` : "/login", request.url));
  }

  const parts = path.split("/").filter(Boolean);

  // The engines, comparisons and guides belong to the landing, without one they are missing too
  // next.config lets a cache in front keep them for a minute. A 404 has the no-store of Next instead, so a site that opens shows its pages at once
  if (parts.length >= 2 && (pageGroups as string[]).includes(parts[0])) {
    if (!site.landing || !pagePaths.has(path)) {
      return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
    }

    const response = NextResponse.next();

    // Only this machine sees the pages of a site that isn't public, a cache in front would hand them to the internet
    if (!site.public) {
      response.headers.set("Cache-Control", "private, no-store");
    }

    // They are built before anybody knows whether the site wants to be found, so the answer says it instead of the page
    if (!listed(site)) {
      response.headers.set("X-Robots-Tag", "noindex, nofollow");
    }

    return response;
  }

  // A game jam has one page under its name and nothing beside it. The page is on its way before it knows its jam, so a 404 has to come from here
  if (parts[0] === "jam" && (parts.length !== 2 || !isSlug(parts[1]) || (await fetchJam(parts[1], request.headers.get("x-ansekai-client"))) === null)) {
    return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
  }

  // Only the signed in admin with the right path gets past this, a guess sees the same 404 as a typo
  // The admin side has its home and a few pages below it, all behind the same check
  if (parts.length >= 1 && !pages.has(parts[0]) && (parts.length === 1 || (parts.length === 2 && adminPages.has(parts[1])))) {
    const state = await adminState(parts[0], request.headers.get("cookie") ?? "", request.headers.get("x-ansekai-client"));

    if (!state) {
      return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
    }
  }

  return NextResponse.next();
}

export const config = {
  // The API, OAuth and the MCP servers have their own gate in the backend, files of the public folder are only pictures
  // Only names with a dot are files: /models/users would reach the admin side without the check above, and so would a favicon.ico nobody made
  matcher: ["/((?!api/|oauth/|mcp$|mcp/docs$|\\.well-known/oauth-|_next/|(?:characters|models|landing|worlds|jams|draco)/.*\\.|logo\\.svg$|icon\\.svg$).*)"],
};
