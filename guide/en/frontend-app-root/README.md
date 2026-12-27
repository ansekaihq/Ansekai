# frontend-app-root: the landing page and the root files of app/

## What it is, in plain words

Ansekai is a backend for multiplayer games plus a web panel. The panel is a Next.js app (React, App Router) in `Ansekai/frontend`. In the App Router, every folder under `frontend/src/app` is a URL and special files (`layout.tsx`, `error.tsx`, `not-found.tsx`, `robots.ts`) have fixed jobs.

This module is the root of `app/`. It holds:

- the public landing page at `/` (`page.tsx`),
- the layout that wraps every page (`layout.tsx`),
- the `/robots.txt` rules (`robots.ts`),
- the "page not found" screen (`not-found.tsx`),
- the "something broke" screen (`error.tsx`).

The landing page holds almost no words. The words come from a content object the admin edits, and every section can be hidden. The page only decides what to show.

## Where it sits

```
browser / crawler / Caddy
        |
   server.mjs + src/proxy.ts   (gate, see the frontend-root module)
        |
   src/app (this module)
        |-- getSite(), siteOrigin()          from src/lib/site.ts  -> backend GET /api/site
        |-- publicOffers()                   from src/lib/listing.ts -> backend GET /api/billing/offers
        |-- landingContent(), heroScenes(), plans   from src/lib
        |-- components: Landing sections, LostPage, SmoothScroll, IrisTransition, CookieNotice
```

Who calls it: Next.js only (routes and special files). It calls the lib helpers above and the UI components. It never talks to the C++ backend directly, only through those helpers.

## Files

| File | What it holds | Where |
|---|---|---|
| `error.tsx` | Client error page for a route, uses `LostPage` with retry, home, panel | [part-1](part-1.md#error-retry--default-export) |
| `layout.tsx` | Fonts `display` and `body`, `metadata`, `viewport`, `pictures` (the script of the picture placeholders), `RootLayout` | [part-1](part-1.md#rootlayout-children--default-export) |
| `not-found.tsx` | 404 page: `NotFound`, it shows `MissingPage` of `components/site` | [part-1](part-1.md#notfound-default-export) |
| `page.tsx` | Landing: `Landing`, `gaugeFills`, `slotScenes`, `generateMetadata`, `StructuredData`, `SiteLanding`, `LandingPage` | [part-1](part-1.md#landing-content-docsurl-language-offers-hero--private) |
| `robots.ts` | `robots()` for `/robots.txt` | [part-1](part-1.md#robots-default-export-async) |

Files next to these that are not in this module: `global-error.tsx` (error in the root layout, brings its own `<html>`), `manifest.ts` (home-screen app info, starts at `/dashboard`), `globals.css` (theme variables, shared elements, the placeholders of pictures), `page.module.css` (styles of the landing), `icon.svg`, and the route folders (`dashboard`, `login`, `setup`, `connect`, `[admin]`, `engines`, `compare`, `guides`, legal pages, `llms.txt`, `sitemap.xml`, `sitemaps`, `share-image`).

## Key concepts

- **Site**: the site settings object (language, content, public flag, docs address) from `getSite()`.
- **Landing content**: what `landingContent(language, site.content)` returns, the admin's words merged with defaults. One block per section, each with a `visible` flag.
- **Scene**: what lies behind the headline, a picture and its video. `lib/hero.ts` makes the list from what the admin saved, a script in the page picks the one of this visit.
- **Listed**: a site is listed for search engines only if it is public, has a landing, and `seo.visible` is on. Three places check it (`generateMetadata`, `robots`, `listed`).
- **Server component**: React code that runs on the server. `SiteLanding` is async and awaits the data.
- **Suspense**: shows a fallback while an async part loads.
- **JSON-LD**: facts for search engines inside a `<script type="application/ld+json">`.
- **Reveal / TiltCard / ScrollWorld**: motion components for scroll-in and tilt effects.

## Reading order for a newcomer

1. `layout.tsx` (small, shows what wraps everything).
2. `robots.ts` (shows the "listed" rule).
3. `not-found.tsx` then `error.tsx` (the two `LostPage` users).
4. `page.tsx`: first `LandingPage` and `SiteLanding` at the bottom, then `generateMetadata`, `StructuredData`, and last the long `Landing`.
5. [ARCHITECTURE.md](../../../frontend/src/app/ARCHITECTURE.md) for flows, failure and recipes.

Turkish: [README.md](../../tr/frontend-app-root/README.md).
