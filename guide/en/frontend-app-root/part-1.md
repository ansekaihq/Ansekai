# frontend-app-root — part 1: the landing page and the root files of app/

## What this part is

Ansekai is a backend for multiplayer games plus a web panel. The `frontend` folder is a Next.js app (React, App Router). Everything under `frontend/src/app` is a route or a special file. This part covers the five files at the root of `app/`: the landing page (`page.tsx`), the root layout (`layout.tsx`), the search-engine rules (`robots.ts`), the "page not found" page (`not-found.tsx`) and the "something broke" page (`error.tsx`).

The landing page is the public front door of the site. Every word on it comes from a content object that the admin can edit and every section can be hidden. The page itself holds almost no text. It decides which sections to show and passes the words down to small components. The other files wrap the page (fonts, scroll, cookie notice), tell search engines what to index, and show friendly screens when a page is missing or crashes.

Two words used here. "Site" is the site settings object (language, content, public flag, docs address) that the frontend fetches from the backend via `getSite()`. "Landing content" is the object `landingContent(language, site.content)` returns: the admin's edited words merged with defaults, one block per section with a `visible` flag.

## How it works from start to finish

```
browser asks "/"
  -> layout.tsx (fonts, SmoothScroll, IrisTransition, CookieNotice)
     -> page.tsx LandingPage
        -> Suspense -> SiteLanding (async server component)
             getSite()  +  publicOffers(x-ansekai-client header)   (parallel)
             landingContent(language, site.content)
             if listed(site): <StructuredData/>   (JSON-LD for search engines)
             <Landing/>   (all sections, each only if visible)
  generateMetadata() runs for the <head> (title, Open Graph, Twitter, robots meta)

crawler asks "/robots.txt" -> robots.ts
unknown URL            -> not-found.tsx -> LostPage
exception while render -> error.tsx     -> LostPage
```

## Files

### `Ansekai/frontend/src/app/error.tsx` — the error page of a route

A client component (`"use client"`). Next.js shows it when rendering a route throws. It reads the words of the current language and renders `LostPage` with three ways out.

#### `Error({ retry })` (default export)
- Parameter: `retry`, a function Next.js gives to try rendering again. The `error` prop is typed `unknown` and not used.
- Uses `useWords().lost` (hook from `components/site/use-language`) for the texts: `errorCode`, `errorTitle`, `errorText`, `go`, `retry`, `retryText`, `home`, `homeText`, `panel`, `panelText`.
- Passes `warm` to `LostPage` (the warmer look for errors, not for a plain 404).
- Three ways: "retry" (brand tone, calls `retry()`), "home" (green, link `/`), "panel" (pink, link `/dashboard`).
- No side effects of its own. Called by Next.js only.
- Note: there is also `global-error.tsx` next to it for errors in the root layout (not part of this chunk).

### `Ansekai/frontend/src/app/layout.tsx` — the root layout around every page

Wraps all pages. Loads two fonts, sets the page title and the phone browser bar color, and mounts three site-wide pieces.

#### `display` (constant)
A local font (`next/font/local`) named Fredoka in weights 300, 400, 500, 600, 700, from `./fonts/fredoka-*.woff2`. It exposes the CSS variable `--font-display`. The comment says Fredoka has no ş, ğ or İ (Turkish letters), so those font files were built with those letters added (script `fonts/build.py`).

#### `body` (constant)
DM Sans from Google Fonts, subsets `latin` and `latin-ext`, CSS variable `--font-body`. (Named `body`, not to be confused with the `<body>` tag.)

#### `metadata` (exported constant)
Default title `Ansekai`, description "Backend infrastructure and a web panel for multiplayer games", application name `Ansekai`. The landing page overrides it with `generateMetadata`.

#### `viewport` (exported constant)
`themeColor: "#5b4bff"`. This colors the browser bar on phones and the edge of a shared link on Discord.

#### `RootLayout({ children })` (default export)
Renders `<html lang="en">` with both font variables as class names, then `<body>` with, inside a `Suspense` (fallback nothing): `SmoothScroll` and `IrisTransition` (motion components); then `children`; then `CookieNotice`. They sit in `Suspense` because they probably read the URL (unclear: the components are not part of this chunk). Edge case: `lang` is always `"en"` here even if the site language is `tr` (unclear whether something else fixes it later).

### `Ansekai/frontend/src/app/not-found.tsx` — the 404 page

#### `metadata` (exported constant)
Title `Page not found · Ansekai`.

#### `Lost({ words, docsUrl })` (private)
Builds the list of ways out and returns `LostPage`. Ways: home (brand, `/`), panel (green, `/dashboard`), and docs (pink, `docsUrl`) only when `docsUrl` is set. Uses the 404 texts `notFoundCode`, `notFoundTitle`, `notFoundText`, and `go`. No `warm` flag.

#### `InLanguage()` (private, async)
Calls `getSite()`, then renders `Lost` with `dictionaries[site.language].lost` and `site.docsUrl`. So the 404 page speaks the language the admin chose.

#### `NotFound()` (default export)
Wraps `InLanguage` in `Suspense` with a fallback that shows `Lost` in English (`dictionaries.en.lost`, no docs link). The fallback shows while the site settings load. Called by Next.js on an unknown URL or when code calls `notFound()`.

### `Ansekai/frontend/src/app/page.tsx` — the landing page

The biggest file. It has the whole layout of the landing in one component, a metadata function, a structured-data component, and the entry component. Styles come from `page.module.css` (CSS module, imported as `styles`).

#### `Landing({ content, docsUrl, language, offers })` (private)
Pure rendering. `content` is the landing content (renamed `c`), `docsUrl` is the docs address or empty string, `language` a string, `offers` the public price offers or null. First it filters `c.stories.items`, dropping rows where the quote or name is empty after trim ("a row left empty in the admin isn't a story"). Then it renders, in this order, each block only if its `visible` flag is true:

1. **Nav** (`c.nav.visible`): `Logo`, an `<nav aria-label="Sections">` with anchor links to `#games`, `#features`, `#rooms`, `#panel`, `#engine`, `#developers`, a docs link (only if `docsUrl`), `#pricing`, `#faq`, each shown only if its section is visible; and `StartLink` (button, labels `nav.start` and `nav.open`).
2. **Hero** (`c.hero`): `HeroVillage` picture and a `Reveal` (scroll-in animation) with `h1` title and text.
3. Inside `<main>`:
   - **Stats** (`c.stats`): `StatStrip` with labels and language.
   - **Highlights** (`c.highlights` and at least one engine): `EngineStrip` with `c.engines.items`.
   - **Quickstart** (`c.quickstart`): ordered list of steps, each numbered from index+1, with title, text and optional `code`; each cell delays its reveal by 80 ms times index.
   - **Marquee** (`c.marquee`, needs games): `GameMarquee`.
   - **World** (`c.world`): `ScrollWorld` with `c.world.steps` as stops.
   - **Worlds** (`#worlds`): `WorldLayers` with the words of `c.worlds`, the card that shows a level and the shapes a room checks.
   - **Games** (`#games`): cards. Each card gets a picture from `crew[index % crew.length]` (from `lib/site-data`): "the pictures stay in the code, a card past the last picture starts again from the first". Uses `TiltCard` and `next/image` with empty alt (decoration).
   - **Features** (`#features`): a "bento" grid of five cells: matchmaking (a fixed fake match "KAYRA 1,842 VS MOONWORM 1,851", hard-coded, not from content), regions (`ServerBrowser`), saves (health and mana bars, decoration), live ops (a track of `tiers`, the first two get the done style `tierDone`), economy (`TiltCard` with three decorative cards).
   - **Rooms** (`#rooms`): `RewindShot` (saw/now words), 32 tick bars (each gets CSS variable `--tick` = index), and a delta size comparison (JSON bar 52 B vs binary bar 14 B; these numbers are hard-coded, the labels come from content).
   - **Physics** (`#physics`): two cards from a tuple array `[card, style, Scene]`: `Physics3d` and `Physics2d`, each with an engine tag; then a "live" line and a list of facts.
   - **Kumi** (`c.kumi`): `KumiTour` (Kumi is the visual/Luau scripting of Ansekai) with `KumiPreview` inside, showing `c.kumi.mistake`.
   - **Connections** (`#connections`): text, security title, a list of ciphers, and `ConnectionLanes` with the connection modes.
   - **Panel** (`#panel`): a fake drawn preview of the web panel (`role="img"` with an aria-label). Hard-coded: studio name "Blackwell Forge", numbers 184,392 online, 12,806 matches, 19 ms ping. The side list comes from `panelGames` and the first is marked active; the bars come from `panelChart` values as percent heights.
   - **Network** (`#network`): `LaunchChart` and `NetworkStatus`.
   - **Engine** (`#engine`): gauges. `Gauge` gets `value`, `label` and a `fill` from `gaugeFills[index % 3]`. Then a footnote.
   - **Files** (`#files`): `SaveSlots`; each slot gets a `scene` from `slotScenes[index % 3]`.
   - **Testing** (`#testing`): a `<dl>` of number/label pairs and a footnote.
   - **Developers** (`#developers`): text, optional docs link with `Arrow`, and `CodeTabs` (`fill`).
   - **Engines** (`#engines`): cards per game engine item. Status `ready`, `progress`, or anything else (soon) picks one of three styles. Optional install command in `<code>` and optional external link (`target="_blank"`, `rel="noopener noreferrer"`).
   - **Demos** (`#demos`, needs items): per demo an article with the image `/landing/inkpop.svg` (always this same picture, `unoptimized`), a logo made by splitting the name at 3 characters (first 3 plain, rest in `<em>`), tags, text, optional `uses`, optional download link (`download` attribute), optional store text.
   - **Stories** (`#stories`, needs at least one valid story): `Stories`.
   - **Pricing** (`#pricing`): `PricingPlans`. Plan ids and featured flags come from the static list `plans` in `lib/site-data` by index (`plans[index]?.id`, `Boolean(plans[index]?.featured)`). `offers` is passed only when `offers?.enabled`. `yearly` is true when payments are enabled and any plan has a `"year"` interval.
   - **FAQ** (`#faq`): `Faq`.
   - **Closing** (`c.closing`): a title and another `StartLink` (label `c.closing.button`, open text `c.nav.open`).
4. **Footer** (`c.footer.visible`): "Ansekai", optional note, a legal nav built from the keys of `legalPaths` (terms, privacy, refunds), the link text from `dictionaries[language].login.legalNames[document]` (falls back to English if `isLanguage(language)` is false), and the credit. The comment says Paddle (payment provider) looks for these links before it sells for the site.

Edge cases: the section ids in the nav must match the section ids below. The Physics section has an id `physics` but no nav link. `connections`, `network`, `files`, `testing`, `engines`, `demos`, `stories` also have no nav link.

#### `gaugeFills` (constant)
`[0.72, 0.9, 0.56]`. How full each engine dial looks. Design values, not content. Used by the Engine section.

#### `slotScenes` (constant)
`["meadow", "peaks", "lake"]`. Pictures of the save slots. Used by the Files section.

#### `generateMetadata()` (exported async)
Called by Next.js for the `<head>`. Gets `getSite()` and `siteOrigin()`, then takes `seo` from the landing content. Builds a share image `{origin}/share-image` (1200x630 PNG). Returns: `metadataBase`, absolute title, description, canonical `/`, robots index/follow only when `site.public && seo.visible` (else noindex, nofollow), OpenGraph (`type: website`, `url: /`, `siteName: Ansekai`, locale `tr_TR` if language is `tr` else `en_US`), and a Twitter `summary_large_image` card. Side effects: a call to fetch the site (network to the backend, probably cached; unclear).

#### `StructuredData({ content, offers, docsUrl })` (private, async)
Emits a `<script type="application/ld+json">` (schema.org data) so search engines read facts. The graph has: `WebSite`, `Organization` (logo `/icon.svg`, `sameAs` the docs when set), `SoftwareApplication` (category `DeveloperApplication`, OS `Linux`, `image` the share image, `publisher` the organization, `softwareHelp` the docs url when set, offers for plans `solo`, `studio`, `live`, each named from the `plans` list in `lib/site-data` (falls back to the id), with price from `monthlyPrice(plan, offers)` (monthly dollar price from `lib/listing.ts`) formatted with 2 decimals, currency, URL `/#pricing`, category `free` when the price is 0 else `subscription`), and `FAQPage` only when the FAQ is visible and has items. The JSON has every `<` replaced by the text `\u003c` so a `<` in an admin's word cannot close the script tag (an injection guard). Uses `dangerouslySetInnerHTML` for that reason; keep the escape.

#### `SiteLanding()` (private, async)
Loads `getSite()` and `publicOffers(header "x-ansekai-client")` at the same time with `Promise.all`. The header holds the client address (set by the proxy; unclear exactly, see `lib/listing.ts`). Computes the landing content. Renders `StructuredData` only if `listed(site)` (public, landing on, seo visible), then `Landing`. `docsUrl` falls back to `""`.

#### `LandingPage()` (default export)
The route component for `/`. Wraps `SiteLanding` in `Suspense` with a null fallback (blank until loaded).

### `Ansekai/frontend/src/app/robots.ts` — robots.txt

#### `robots()` (default export, async)
Builds `/robots.txt`. If the site is not public, or has no landing, or the SEO visible flag is off, returns `disallow: "/"` for all agents (a private site gets nothing listed). Otherwise allows `/` and disallows `/api/`, `/dashboard`, `/login`, `/setup`, adds `sitemap: {origin}/sitemap.xml` and `host: origin`. Uses `getSite`, `siteOrigin`, `landingContent`. The sitemap route lives in `app/sitemap.xml/route.ts`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `viewport.themeColor` | `#5b4bff` | phone browser bar and Discord link edge color |
| `display` font weights | 300-700 | Fredoka files, variable `--font-display` |
| `body` font subsets | latin, latin-ext | DM Sans, variable `--font-body` |
| `gaugeFills` | 0.72, 0.9, 0.56 | engine dial levels |
| `slotScenes` | meadow, peaks, lake | save slot pictures |
| share image | `/share-image`, 1200x630 | Open Graph and Twitter picture |
| Tick bars | 32 | decorative bars in Rooms |
| Delta sizes | 52 B vs 14 B | hard-coded bars in Rooms |
| Reveal delays | index x 60/80/90 ms | stagger per list |
| Sellable plans in JSON-LD | solo, studio, live | prices listed for search |
| Robots disallow | /api/, /dashboard, /login, /setup | hidden from crawlers |

## Things that bite

- Hidden sections: the nav links check the same `visible` flags as the sections. If you add a section, add both.
- Lists that use `index % length` (crew, gaugeFills, slotScenes) repeat pictures; they never crash on more items.
- Pricing relies on index matching between `c.pricing.plans` (words) and `plans` in `lib/site-data` (ids). If the admin has more plan cards than `plans` entries, the id is `undefined`.
- The `StructuredData` `<` escape must stay.
- Three places decide "is this site listed" (`generateMetadata`, `robots`, `listed`). They must agree: public, landing on, `seo.visible`.
- `error.tsx` is a client component; do not use server-only calls in it. `not-found.tsx` is server and uses `Suspense` because `getSite()` is async.
- Hard-coded demo numbers (Panel preview, matchmaking names) do not come from the admin content.
- The demo picture is always `inkpop.svg`, whatever the demo name.

## How to change it

- **Add a new landing section:** add its block (with `visible`) to the content type and defaults in `lib/landing.ts` (and the admin editor), add the words in `lib/i18n` if needed, then add a `{c.x.visible && (<section id="x" ...>)}` block in `Landing` in `page.tsx`, styles in `page.module.css`, and a nav link in the nav block if wanted.
- **Add another way out on the error or 404 page:** add an item to the `ways` array in `error.tsx` or in `Lost` in `not-found.tsx` and the texts to `dictionaries[...].lost` in `lib/i18n`.
- **Change what crawlers may read:** edit the `disallow` list in `robots.ts`.
- **Change fonts or the phone bar color:** edit `display`, `body` or `viewport` in `layout.tsx`.
- **Add a plan to search-engine prices:** add its id to `sellable` in `StructuredData` (it must be a `PlanId`).
