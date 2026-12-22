# frontend-app-root: architecture

Scope: `page.tsx`, `layout.tsx`, `robots.ts`, `not-found.tsx`, `error.tsx` in `Ansekai/frontend/src/app`. Details per symbol: [part-1](../../../guide/en/frontend-app-root/part-1.md). Index: [README](../../../guide/en/frontend-app-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `layout.tsx` wraps every page: fonts, `SmoothScroll`, `IrisTransition` (inside `Suspense`), then children, then `CookieNotice`.
- `page.tsx` is the landing. `LandingPage` -> `Suspense` -> `SiteLanding` -> `StructuredData` + `Landing`. `generateMetadata` fills the `<head>`.
- `robots.ts` answers `/robots.txt`.
- `not-found.tsx` and `error.tsx` both render `LostPage` (from `components/site/lost-page`) with a list of "ways out".
- Helpers they use: `getSite`, `siteOrigin` (`src/lib/site.ts`), `landingContent` (`src/lib/landing.ts`), `publicOffers`, `listed`, `monthlyPrice` (`src/lib/listing.ts`), `plans`, `crew` (`src/lib/site-data`), `dictionaries` (`src/lib/i18n`).

## Main data flows

Landing render:

```
GET /  -> server.mjs sets x-ansekai-client -> proxy.ts gate -> app/page.tsx
  SiteLanding:
    Promise.all( getSite()  -> backend /api/site
               , publicOffers(client) -> backend /api/billing/offers, no-store )
    landingContent(language, site.content)
    listed(site) ? <StructuredData/> : nothing
    <Landing content docsUrl language offers/>
```

Crawler:

```
GET /robots.txt -> robots(): getSite + siteOrigin + landingContent
   not public || no landing || !seo.visible -> Disallow: /
   else Allow: /, Disallow: /api/ /dashboard /login /setup, Sitemap + Host
```

Errors:

```
unknown URL -> NotFound -> Suspense( fallback: Lost in English )
                              -> InLanguage: getSite -> Lost in site language (+ docs way)
render throws in a route -> error.tsx (client, useWords) -> LostPage warm
render throws in layout  -> global-error.tsx (own <html>)   (not in this module)
```

## State and where it lives

- No state of its own. No database, no files written, no memory cache here.
- Site settings and offers live in the backend and are fetched on each render (offers use `cache: "no-store"`; whether `fetchSite` caches is unclear, see `src/lib/site-fetch.ts`).
- Fonts are files in `app/fonts/` (`fredoka-*.woff2`) bundled by `next/font/local`.
- Hard-coded design data in `page.tsx`: `gaugeFills`, `slotScenes`, the fake Panel preview numbers, the matchmaking sample, the 52 B vs 14 B bars, 32 tick bars.

## Threads and locks

None in this code. Server components are async functions that await in parallel with `Promise.all`. `error.tsx` runs in the browser.

## How it fails and recovers

- A throw while rendering a route shows `error.tsx`; the "retry" button calls the `retry` function from Next.js.
- A failure in the root layout shows `global-error.tsx`.
- Unknown URL shows `not-found.tsx`. If `getSite()` is slow, the English fallback shows first.
- If the site is private or unlisted, `robots.ts` and `generateMetadata` both say no index.
- Empty admin rows are dropped (stories with empty quote or name). A section hidden in the admin simply is not rendered.
- (unclear: what `getSite()` returns when the backend is down; see `fallbackSite` in `src/lib/site-fetch.ts`.)

## Security boundaries

- Admin words are untrusted. `StructuredData` replaces every `<` with `<` so a word cannot close the script tag. Keep this.
- External links use `rel="noopener noreferrer"` with `target="_blank"`.
- `robots.ts` hides `/api/`, `/dashboard`, `/login`, `/setup`. This only asks crawlers; real access control is in `proxy.ts`.
- `error.tsx` ignores the `error` object, so no error text leaks to the page.
- The client address header `x-ansekai-client` is set by `server.mjs` and forwarded to the backend for offers.

## Performance limits

- The two backend calls run in parallel, but the landing waits for both.
- The page is large (a long single `Landing` component); lists use `index % length` so any number of items is safe.
- Images use `next/image`; the demo image is `unoptimized`.

## How it is tested

No test files cover this module (the only tests in `frontend` are `src/lib/kumi/layout.test.ts`, `import.test.ts`, `compile.test.ts`, which are about Kumi). (unclear: any browser e2e run elsewhere.)

## How to add / change

- New landing section: add its block with `visible` to the content type and defaults in `src/lib/landing.ts` (and the admin editor), words in `src/lib/i18n` if needed, then a `{c.x.visible && (<section id="x">)}` block in `Landing`, styles in `page.module.css`, and a nav link if wanted (use the same `visible` check).
- New way out on 404 or error: add an item to `ways` in `Lost` (`not-found.tsx`) or in `error.tsx`, and texts in `dictionaries[...].lost`.
- Crawler rules: edit the `disallow` list in `robots.ts`.
- Fonts or phone bar color: `display`, `body`, `viewport` in `layout.tsx`.
- A plan in search prices: add its id to `sellable` in `StructuredData` (must be a `PlanId`).
- Change the "listed" rule: change `generateMetadata`, `robots` and `listed` together.
