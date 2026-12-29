# frontend-app-root: architecture

Scope: `page.tsx`, `layout.tsx`, `robots.ts`, `not-found.tsx`, `error.tsx` in `Ansekai/frontend/src/app`. Details per symbol: [part-1](../../../guide/en/frontend-app-root/part-1.md). Index: [README](../../../guide/en/frontend-app-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `layout.tsx` wraps every page: fonts, a script in the `<head>` that marks every picture once it is there (its placeholder is in `globals.css`), `SmoothScroll`, `IrisTransition` (inside `Suspense`), then children, then `CookieNotice`.
- `page.tsx` is the landing. `LandingPage` -> `Suspense` -> `SiteLanding` -> `StructuredData` + `Landing`. `generateMetadata` fills the `<head>`.
- `robots.ts` answers `/robots.txt`.
- `not-found.tsx` and `error.tsx` both render `LostPage` (from `components/site/lost-page`) with a list of "ways out".
- Helpers they use: `getSite`, `siteOrigin` (`src/lib/site.ts`), `landingContent` (`src/lib/landing.ts`), `publicOffers`, `listed`, `monthlyPrice`, `plansOnShow` (`src/lib/listing.ts`), `cardsOf` (`src/lib/plan-cards.ts`), `heroScenes`, `heroStyle`, `heroPick` (`src/lib/hero.ts`), `crew`, `pictureAlt` (`src/lib/site-data`).

## Main data flows

Landing render:

```
GET /  -> server.mjs sets x-ansekai-client -> proxy.ts gate -> app/page.tsx
  SiteLanding:
    Promise.all( getSite()  -> backend /api/site
               , publicOffers(client) -> backend /api/billing/offers, no-store )
    landingContent(language, site.content)
    listed(site) ? <StructuredData/> : nothing
    <Landing content docsUrl language offers hero/>
```

The scene behind the headline:

```
site.hero (order and shown scenes, {} while the admin changed nothing)
  -> heroScenes(hero, language)     at least one, the ones of the site when nothing was saved
  -> in the section: <style> heroStyle | <script> heroPick | <HeroScene>
browser, before the section is drawn:
  heroPick: last scene of this tab (sessionStorage "hero") + order -> the next one -> data-hero on the section + preload of its picture
```

A picture anywhere on the site:

```
<head> script: <html data-pictures>, one listener for load and error of every <img>
  no data-there      -> placeholder (globals.css)
  load               -> data-there="yes" -> fades in
  error              -> data-there="no"  -> no placeholder, the alternative text shows
```

Crawler:

```
GET /robots.txt -> robots(): getSite + siteOrigin + landingContent
   not public || no landing || !seo.visible -> Disallow: /
   else Allow: /, Disallow: /api/ /dashboard /login /setup, Sitemap + Host
```

Errors:

```
unknown URL -> NotFound -> MissingPage (client, useSite) -> LostPage in English, then in the site language (+ docs way)
render throws in a route -> error.tsx (client, useWords) -> LostPage warm
render throws in layout  -> global-error.tsx (own <html>)   (not in this module)
```

## State and where it lives

- No state of its own on the server. No database, no files written, no memory cache here. In the browser: `sessionStorage` key `hero`, the last scene of this tab. No cookie is set for it.
- Site settings and offers live in the backend and are fetched on each render (offers use `cache: "no-store"`; whether `fetchSite` caches is unclear, see `src/lib/site-fetch.ts`).
- Fonts are files in `app/fonts/` (`fredoka-*.woff2`) bundled by `next/font/local`.
- Hard-coded design data in `page.tsx`: `gaugeFills`, `slotScenes`, the fake Panel preview numbers, the matchmaking sample, the 52 B vs 14 B bars, 32 tick bars.

## Threads and locks

None in this code. Server components are async functions that await in parallel with `Promise.all`. `error.tsx` runs in the browser.

## How it fails and recovers

- A throw while rendering a route shows `error.tsx`; the "retry" button calls the `retry` function from Next.js.
- A failure in the root layout shows `global-error.tsx`.
- Unknown URL shows `not-found.tsx`. It is plain HTML in English until `/api/site` answered in the browser. It must stay without `headers()`: it belongs to every route, and one that reads a header keeps the pages of `lib/pages` from being built into plain HTML (the build then fails).
- Without scripts the first scene shows its picture, and pictures have no placeholder.
- If the site is private or unlisted, `robots.ts` and `generateMetadata` both say no index.
- Empty admin rows are dropped (stories with empty quote or name). A section hidden in the admin simply is not rendered.
- (unclear: what `getSite()` returns when the backend is down; see `fallbackSite` in `src/lib/site-fetch.ts`.)

## Security boundaries

- Admin words are untrusted. `StructuredData` replaces every `<` with the text `\u003c` so a word cannot close the script tag. Keep this.
- The scenes of an admin go into a `<style>` and a `<script>` of the page. `heroScenes` keeps only ids that are UUIDs and a color of six hex letters, the server checks the same fields before it saves them, and `heroPick` escapes `<`.
- External links use `rel="noopener noreferrer"` with `target="_blank"`.
- `robots.ts` hides `/api/`, `/dashboard`, `/login`, `/setup`. This only asks crawlers; real access control is in `proxy.ts`.
- `error.tsx` ignores the `error` object, so no error text leaks to the page.
- The client address header `x-ansekai-client` is set by `server.mjs` and forwarded to the backend for offers.

## Performance limits

- The two backend calls run in parallel, but the landing waits for both.
- The page is large (a long single `Landing` component); lists use `index % length` so any number of items is safe.
- Images use `next/image`; the demo image is `unoptimized`. Their alt texts come from `pictureAlt` in `lib/site-data`, not from the words of the admin.
- A visit loads one scene: the script preloads its picture, the pictures of the others are hidden and lazy, the video starts after hydration.
- The foot is `PageLinks` (`components/pages`), the way to every engine page, comparison and guide.

## How it is tested

No test files cover this module (`npm test` runs the tests of `src/lib`, with a look through the admin side for requests past its helper, and the tests of Kumi). (unclear: any browser e2e run elsewhere.)

## How to add / change

- New landing section: add its block with `visible` to the content type and defaults in `src/lib/landing.ts` (and the admin editor), words in `src/lib/i18n` if needed, then a `{c.x.visible && (<section id="x">)}` block in `Landing`, styles in `page.module.css`, and a nav link if wanted (use the same `visible` check).
- New way out on 404 or error: add an item to `ways` in `MissingPage` (`components/site/missing-page.tsx`) or in `error.tsx`, and texts in `dictionaries[...].lost`.
- Scenes behind the headline: the admin side, or `builtIn` in `src/lib/hero.ts` for the ones that come with the site.
- Placeholder of pictures: `globals.css` and the script `pictures` in `layout.tsx`.
- Crawler rules: edit the `disallow` list in `robots.ts`.
- Fonts or phone bar color: `display`, `body`, `viewport` in `layout.tsx`.
- Plans and their prices, on the page, in the data for search engines and in `llms.txt`: all three show the cards of `cardsOf(plansOnShow(...))`, so a plan the admin sells is in all of them. Without a card the section, `offers` and the part of `llms.txt` stay away.
- Change the "listed" rule: change `generateMetadata`, `robots` and `listed` together.
