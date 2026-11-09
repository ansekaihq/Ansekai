import { NextResponse, type NextRequest } from "next/server";

import { adminState, fetchSite } from "@/lib/site-fetch";

// A path that no page has, so the visitor gets the usual 404 page with a 404 status
const missing = "/_/missing";

// The first part of every path that has its own page, any other single part could only be the admin side
const pages = new Set(["", "dashboard", "login", "setup"]);

// Decides before any page renders: setup first, then who may see the site at all
export async function proxy(request: NextRequest) {
  const site = await fetchSite(request.headers.get("x-anteiku-client"));
  const path = request.nextUrl.pathname;

  // A server that isn't set up shows nothing to the internet, this machine goes to the setup
  if (!site.setup) {
    if (!site.local) {
      return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
    }

    return path === "/setup" ? NextResponse.next() : NextResponse.redirect(new URL("/setup", request.url));
  }

  if (path === "/setup") {
    return NextResponse.redirect(new URL("/", request.url));
  }

  if (!site.public && !site.local) {
    return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
  }

  if (path === "/" && !site.landing) {
    return NextResponse.redirect(new URL("/login", request.url));
  }

  // Only the signed in admin with the right path gets past this, a guess sees the same 404 as a typo
  const parts = path.split("/").filter(Boolean);

  // The admin side has its home and a page for the landing words, both behind the same check
  if (parts.length >= 1 && !pages.has(parts[0]) && (parts.length === 1 || (parts.length === 2 && parts[1] === "landing"))) {
    const state = await adminState(parts[0], request.headers.get("cookie") ?? "", request.headers.get("x-anteiku-client"));

    if (!state) {
      return NextResponse.rewrite(new URL(missing, request.url), { status: 404 });
    }
  }

  return NextResponse.next();
}

export const config = {
  // The API has its own gate in the backend, files of the public folder are only pictures
  matcher: ["/((?!api/|_next/|characters/|models/|draco/|logo.svg|icon.svg|favicon.ico).*)"],
};
