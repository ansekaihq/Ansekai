# frontend-lib: module index

## What it is, in plain words

Ansekai is a backend for multiplayer games. Words you need first:

- **main**: the central Ansekai server. It runs the website, the panel (the logged-in dashboard) and the network. A **node** is an extra server that joins the main and holds games; it has no website.
- **Tsunagi**: the io_uring network engine Ansekai is built on. **Kura**: the object store built on Tsunagi.
- **room**: a short-lived game session. **plugin**, **loop**, **room template**: Luau scripts (Luau is the scripting language the server runs) written by a game owner. **Kumi**: the visual way to draw those scripts as nodes.
- **world**: a saved physics scene (walls, floors, boxes) that rooms use. **Paddle**: the company that sells the plans and takes the card.

`frontend/src/lib` is the **toolbox of the website**. The website is a Next.js app in `Ansekai/frontend`. This folder holds plain TypeScript files that pages and components import. There is no server in it and no database. It does four kinds of work:

1. **Ask the backend** over HTTP (`auth.ts`, `site-fetch.ts`, `site.ts`, `listing.ts`) and give back typed answers.
2. **Hold words and data**: all texts in English and Turkish (`i18n.ts`, `landing.ts`, `legal.ts`), the engine pages, comparisons and guides (`pages/`), the scenes behind the headline (`hero.ts`), option lists (`modules.ts`, `countries.ts`), demo data (`site-data.ts`), starter scripts (`starter-code.ts`).
3. **Format things for display**: money, dates, bytes, avatar letters, chart numbers, colors (`billing.ts`, `format.ts`, `initials.ts`, `metrics.ts`, `color.ts`).
4. **Small browser tools**: load Paddle.js, measure ping, find regions, read a world file, keep a safe return address after sign in, turn Markdown into safe HTML (`paddle.ts`, `ping.ts`, `use-regions.ts`, `world-file.ts`, `return-to.ts`, `markdown.ts`).

The subfolder `kumi/` (the Kumi graph compiler) is a separate module, see [frontend-kumi](../frontend-kumi/README.md). It is not covered here.

## Where it sits

```
browser
  |  HTTP
  v
server.mjs (custom Next server, adds header x-ansekai-client = visitor address)
  |
  v
proxy.ts --------> lib/site-fetch.ts (fetchSite, adminState), lib/pages (which pages exist), lib/listing.ts (listed)
  |
  v
app/*  pages and routes  ------------>  lib/*  (this module)
components/*  ----------------------->  lib/*
                                          |
                                          |  fetch (cookie + x-ansekai-client + x-ansekai-frontend secret)
                                          v
                                   backend of the main  (/api/site, /api/auth/me, /api/games, /api/billing ...)

browser only:  lib/paddle.ts -> cdn.paddle.com        lib/ping.ts, use-regions.ts -> /api/network/ping
```

Who calls it: pages under `app/` and components under `components/`. Many files are used in only one or two places (for example `known-apps.ts` only by `components/ui/app-mark.tsx`, `world-file.ts` only by the world pages).

What it calls: the backend of the main (HTTP), `cdn.paddle.com` (script), the browser (`sessionStorage`, `performance`, `navigator`), and the `marked` library. Files import each other (see ARCHITECTURE.md) and `metrics.ts` has a type import from `components/metric-chart`.

## Files

Part 1 is [part-1.md](part-1.md), part 2 is [part-2.md](part-2.md).

| File | What it holds | Where |
|---|---|---|
| `auth.ts` | Types of backend answers (`User`, `Game`, `GameDetail`, module setting types) and server-only fetchers (`getCurrentUser`, `getGames`, `getGame`, ...) | [part-1](part-1.md#ansekaifrontendsrclibauthts--types-of-backend-answers-and-the-server-side-fetchers) |
| `billing.ts` | Types of subscriptions, offers, balance; money and date text helpers; `billing.test.ts` tests the interval a card shows | [part-1](part-1.md#ansekaifrontendsrclibbillingts--money-and-subscription-types-and-text-helpers) |
| `costs.ts` | Types of the page Costs, the services with their colors, and its texts: money, months, amounts and prices | [Costs](../frontend-dashboard-costs/part-1.md#ansekaifrontendsrclibcoststs) |
| `color.ts` | `isHex`, `fromHsv`, `toHsv`, `contrast`, `lettersOn`: colors as the color picker and the mail editor handle them | [part-1](part-1.md#ansekaifrontendsrclibcolorts-colors-and-how-well-they-can-be-read) |
| `countries.ts` | `countryCodes` (allowed buyer countries) and `guessCountry` | [part-1](part-1.md#ansekaifrontendsrclibcountriests--buyer-countries) |
| `format.ts` | `toneOf`, `timeAgo`, `playerName`, `typeOf`, `bytes` | [part-1](part-1.md#ansekaifrontendsrclibformatts--small-display-helpers) |
| `hero.ts` | The scenes behind the headline of the landing, their rules and the script that picks one: `heroScenes`, `savedScenes`, `sceneToShow`, `heroStyle`, `heroPick` | [part-1](part-1.md#ansekaifrontendsrclibherots-the-scenes-behind-the-headline-of-the-landing) |
| `i18n.ts` | All panel texts in English and Turkish, `Language`, `isLanguage` | [part-1](part-1.md#ansekaifrontendsrclibi18nts--texts-of-the-site-in-english-and-turkish) |
| `initials.ts` | Two letters for an account without a picture | [part-1](part-1.md#ansekaifrontendsrclibinitialsts--letters-for-an-avatar) |
| `known-apps.ts` | Logos of AI apps that connect over MCP, `knownApp` | [part-1](part-1.md#ansekaifrontendsrclibknown-appsts--logos-of-ai-apps) |
| `jams.ts`, `jam-scenes.ts` | Types and texts of the game jams, their pictures | [frontend-jams](../frontend-jams/part-1.md#libjamsts) |
| `landing.ts` | Every word of the landing page, both languages, and the merge of admin edits | [part-2](part-2.md#frontendsrcliblandingts--every-word-of-the-landing-page-in-english-and-turkish-plus-the-merge-logic) |
| `legal.ts` | Terms, privacy and refund text, both languages, `legalVersion`, `legalText` | [part-2](part-2.md#frontendsrcliblegalts--terms-privacy-policy-and-refund-policy-in-english-and-turkish) |
| `listing.ts` | `publicOffers`, `listed`, `monthlyPrice`, `plansOnShow` | [part-2](part-2.md#frontendsrcliblistingts--what-paddle-sells-and-whether-search-engines-may-list-the-site) |
| `markdown.ts` | `renderMarkdown` and `renderInline`: Markdown to safe HTML | [part-2](part-2.md#frontendsrclibmarkdownts--turns-docs-markdown-into-safe-html) |
| `metrics.ts` | Chart types and number formatters | [part-2](part-2.md#frontendsrclibmetricsts--types-and-number-formatters-for-the-charts) |
| `modules.ts` | Game modules menu and option lists of module settings | [part-2](part-2.md#frontendsrclibmodulests--the-option-lists-of-module-settings) |
| `pages/` | The engine pages, comparisons and guides: the list, their content and types, and the place (pictures and colors) of each | [part-2](part-2.md#frontendsrclibpages-engine-pages-comparisons-and-guides) |
| `paddle.ts` | `loadPaddle`, `onPaddleEvent`, checkout types | [part-2](part-2.md#frontendsrclibpaddlets--loads-paddlejs-and-shares-its-events) |
| `ping.ts` | `timePing`, `speedOf` | [part-2](part-2.md#frontendsrclibpingts--measure-the-ping-from-this-browser-to-a-server) |
| `plan-cards.ts` | `cardsOf`, `editableWords`: the cards of the plans on the landing and the words of the admin on them | [part-2](part-2.md#frontendsrclibplan-cardsts--the-cards-of-the-landing) |
| `plans.ts` | `Plan`, `OwnPlan`, `perksOf`, `statsOf`, `ownPlan` and the texts of numbers; `plans.test.ts` tests it | [part-2](part-2.md#frontendsrclibplansts--plans-and-their-texts-written-from-the-limits) |
| `app-code.ts` | Remembers the code of the authenticator app that was used last in this tab | [the gate of the admin side](../frontend-app-admin/part-3.md#libapp-codets--a-code-of-the-app-that-was-used) |
| `came-from.ts` | `cameFrom` | [part-2](part-2.md#frontendsrclibcame-fromts--which-link-somebody-came-with) |
| `return-to.ts` | `safeReturn`, `invitation`, `keptReturn`, `takeReturn`, `returnKey` | [part-2](part-2.md#frontendsrclibreturn-tots--where-a-sign-in-goes-on-to) |
| `site-data.ts` | `siteDescription`, `pictureAlt`, demo pictures, chart numbers, `codeSamples` | [part-2](part-2.md#frontendsrclibsite-datats--pictures-chart-numbers-code-samples) |
| `site-fetch.ts` | `Site`, `fetchSite`, `adminState`, `adminNetwork`, `backendHeaders`, `fallbackSite` | [part-2](part-2.md#frontendsrclibsite-fetchts--ask-the-backend-about-the-site-and-the-admin-state) |
| `site.ts` | Page-side `getSite`, `siteOrigin`, `originOf` | [part-2](part-2.md#frontendsrclibsitets--the-page-side-version-of-fetchsite) |
| `sitemaps.ts` | Hand-written sitemap XML helpers | [part-2](part-2.md#frontendsrclibsitemapsts--hand-written-sitemaps) |
| `starter-code.ts` | What a new plugin, loop or room starts with | [part-2](part-2.md#frontendsrclibstarter-codets--what-a-new-script-starts-with) |
| `use-regions.ts` | React hook `useRegions`: regions with this browser's ping | [part-2](part-2.md#frontendsrclibuse-regionsts--react-hook-regions-of-the-network-with-this-browsers-pings) |
| `world-file.ts` | `readWorld`, `writeWorld` for the `AWLD` world file | [part-2](part-2.md#frontendsrclibworld-filets--read-and-write-the-file-of-a-world) |

Each part file also ends with three sections: "Settings, constants and limits", "Things that bite" and "How to change it".

## Key concepts

- **Server-only vs client-safe.** `auth.ts` and `site.ts` start with `import "server-only"`; a client component must not import them (types only, with `import type`). `site-fetch.ts` has no such guard because `proxy.ts` uses it.
- **Closed by default.** If the backend cannot be reached, `fetchSite` returns `fallbackSite`, a closed site. A private site never opens because its server is down.
- **Visitor address and secret.** The custom server puts the visitor address in `x-ansekai-client`. `backendHeaders` sends it with the secret `ANSEKAI_FRONTEND_SECRET`, so the backend can tell "this machine" from "the internet".
- **Fetchers fail in different ways.** Some swallow errors and return a safe default, some throw. See "Things that bite" in part 1.
- **Two languages, two copies.** `i18n.ts` is type-checked (a missing key is a compile error). `landing.ts` and `legal.ts` are two separate copies kept equal by hand.
- **Landing text merge.** The admin saves only what changed (`changedFrom`); the page lays it over the defaults (`merge`, `landingContent`).
- **Plans come from the server.** The admin makes them there. `plans.ts` writes their texts from the limits, so no text tells another number. Only the pages for search engines name prices as fixed text.
- **Safe Markdown.** `markdown.ts` escapes raw HTML and allow-lists link and image addresses.
- **Return address.** After sign in only three destinations are allowed (`safeReturn`): `/connect?request=<uuid>`, `/jam/<name>` with or without `?code=`, and `/dashboard/jams` with or without `?jam=` and `&code=`.

## Reading order for a newcomer

1. This page, then [ARCHITECTURE.md](../../../frontend/src/lib/ARCHITECTURE.md) for the big picture.
2. [part-1](part-1.md): "How it works from start to finish", then `auth.ts` and `billing.ts`.
3. [part-2](part-2.md): "How it works from start to finish", then `site-fetch.ts`, `site.ts`, `listing.ts`.
4. `i18n.ts`, then `landing.ts` (the merge logic).
5. The small helpers as you need them (`format.ts`, `paddle.ts`, `use-regions.ts`, `world-file.ts`).
6. "Things that bite" and "How to change it" at the end of each part before you edit anything.

Turkish version: [../../tr/frontend-lib/README.md](../../tr/frontend-lib/README.md).
