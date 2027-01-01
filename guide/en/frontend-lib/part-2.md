# frontend-lib — part 2: landing text, legal text, and the small helpers (landing.ts to world-file.ts)

## What this part is

Ansekai is a backend for multiplayer games. Its web site is a Next.js app in `Ansekai/frontend`. The folder `frontend/src/lib` holds plain TypeScript helpers that pages and components import. This part covers the second half of that folder, in alphabetical order: `landing.ts`, `legal.ts`, `listing.ts`, `markdown.ts`, `metrics.ts`, `modules.ts`, the folder `pages/`, `paddle.ts`, `ping.ts`, `plan-cards.ts`, `plans.ts`, `return-to.ts`, `site-data.ts`, `site-fetch.ts`, `site.ts`, `sitemaps.ts`, `starter-code.ts`, `use-regions.ts` and `world-file.ts`.

Words you need. **main** is the server that has the site and the admin panel. A **node** is another Ansekai server in the network that only runs games; it has no site. A **room** is a short-lived game session that runs on the server. A **plugin**, a **loop** and a **room template** are Luau scripts (Luau is the scripting language the server runs) that a game owner writes. **Kumi** is the visual way to draw those scripts as nodes. **Tsunagi** is the io_uring network engine, **Kura** is the file/object store. A **world** is a saved physics scene (walls, floors, boxes) that rooms use. **Paddle** is the payment company that sells the plans. The **panel** is the logged-in dashboard of the site; the **admin side** is a hidden page where the site owner edits the site.

Most of these files hold either data (text of the landing page, text of the legal pages, option lists for module settings) or tiny helpers (format a number, measure a ping, load Paddle, read a world file). Two files talk to the backend: `site-fetch.ts` and `listing.ts`. None of the files here changes anything on disk. Only `paddle.ts`, `use-regions.ts`, `ping.ts` and `return-to.ts` touch the browser (script tag, network, sessionStorage).

## How it works from start to finish

The most important flow is "a visitor opens the home page".

```
browser -> custom server.mjs (adds header x-ansekai-client = visitor address)
        -> Next page app/page.tsx
              getSite()  [site.ts]  -> fetchSite(client) [site-fetch.ts] -> GET backend /api/site
              publicOffers(client) [listing.ts]         -> GET backend /api/billing/offers
              landingContent(language, site.content) [landing.ts]
                    = merge(default text of that language, text the admin changed)
              plansOnShow(site, offers) [listing.ts]    -> the plans a visitor can have
              cardsOf(pricing, plans, language) [plan-cards.ts] -> the pricing cards, with perksOf [plans.ts]
              monthlyPrice(plan, offers) [listing.ts]   -> price for search engines and llms.txt
              heroScenes(site.hero, language) [hero.ts] -> the scenes behind the headline
              page uses crew / panelGames / panelChart / codeSamples [site-data.ts]
```

1. The visitor's address is put in a header by the custom server. `getSite` reads it and passes it to `fetchSite`. The backend uses it to tell "this machine" from "the internet" (a site that is not public only answers the machine it runs on).
2. If the backend is down or answers an error, `fetchSite` returns `fallbackSite`, which is a closed site. A private site must never open because its server crashed.
3. The landing text is a big object. The code has a default English copy and a default Turkish copy. The admin may change words, and only the changes are saved (`changedFrom`). When the page is drawn, `landingContent` puts the saved changes on top of the default (`merge`). A field added to the code later still shows its default on old sites.
4. Search engine files (`robots`, `sitemap.xml`, `llms.txt`) use `listed(site)` to decide whether the site may be shown, and use `sitemaps.ts` to write XML.

Second flow, "a game owner edits a plugin": the panel pages `plugin-list.tsx`, `loop-list.tsx` and `room-list.tsx` call `pluginStarter`, `loopStarter`, `roomStarter` to fill the editor of a new script. The settings pages of modules read the option lists of `modules.ts`.

Third flow, "paying": `checkout-form.tsx` and `balance-view.tsx` call `loadPaddle` (once per page), then `onPaddleEvent` to hear the totals, then `Checkout.open`.

## Files

### `frontend/src/lib/landing.ts` — every word of the landing page, in English and Turkish, plus the merge logic

This is the biggest file. It defines the type `LandingContent` (one field per section of the landing page), two full default copies (`english`, `turkish`), the order of sections, and the three functions that combine defaults with what the admin changed. Pictures, chart data and the fill of the dials stay in code (`site-data.ts`); only words and lists live here. Every section has a `visible` flag so the admin can hide it. The header comment says: the admin can change any of it and hide any section.

#### `type Item<Fields extends string>`
A private helper type: an object whose keys are the given names and whose values are all strings. `Item<"title" | "text">` means `{ title: string; text: string }`. It only exists to keep the big type short.

#### `type LandingContent`
The shape of all landing text. Sections, in the order of the type:
- `seo`: `visible` (false means search engines may not list the site), `title`, `description` for search results and shared links.
- `nav`: words of the top menu: games, features, rooms, panel, engine, developers, docs, pricing, faq, start, open.
- `hero`: the big title and text on top.
- `stats`: words for four live numbers (online, matches, games, uptime). The numbers come from the server; only the labels are here. Default `visible: false` in both languages, because a new server would look empty. The admin turns it on.
- `highlights`: the "Works with" label above a row of engines. The engines themselves come from `engines`.
- `quickstart`: title and three `steps`, each with `title`, `text`, `code`.
- `marquee`: a label and a list `games` of `{ name, genre }`. Default is an empty list; the admin picks real games of this server.
- `world`: three steps (players arrive, match gets made, world goes live).
- `worlds`: the card of the feature Worlds: title, text, three steps, the names of its two layers (`sees`, `checks`) and what is said of a move (`wall`, `back`).
- `games`: title and four `cards` (Action, Adventure, RPG, Survival).
- `features`: title, `matchmaking`, `regions` (many labels used by the live region ping box: closest, server, servers, measuring, connection, jitter, webtransport, ready, missing), `saves`, `liveOps` (with a list of `tiers`), `economy`.
- `rooms`: title, text, `rewind` (lag compensation; `saw` and `now` are labels of a picture), `ticks`, `delta` (only what changed; `json` and `binary` are labels).
- `physics`: title, text, `three` (Jolt 3D), `two` (Box2D 2D), `facts` list, `live` caption.
- `kumi`: title, text, `points` list, and `mistake` (a sample error message drawn on a node).
- `connections`: title, text, `modes` list of `{ name, text, browsers, lost }`, plus labels `browsers`, `lost`, `waits`, `drops`, `security`, and `ciphers` (a list of cipher names).
- `panel`: title, text and three labels of the fake panel picture.
- `network`: title, text, chart captions, and many status words for the 90-day status bar (operational, degraded, underMaintenance, noData, quiet, regionDown, stopped, minutes, hours...). `regionDown` uses a `{region}` placeholder; `minutes` and `hours` use `{n}`.
- `engine`: the Tsunagi section with three `gauges` (`value`, `label`) and a `footnote`.
- `files`: the Kura section, a "Load game" picture, three `slots`, a footnote.
- `testing`: sanitizers and fuzzers, two `numbers`, a footnote.
- `developers`: title, text and the label of the docs button.
- `engines`: a list of SDK cards with `name`, `status`, `state`, `text`, `install`, `link`, `href`. A comment says status is `ready`, `progress` or `soon` and picks the colour of the tag; an empty `href` shows no link.
- `demos`: games made with Ansekai (`name`, `tags`, `text`, `uses`, `download`, `href`, `store`).
- `jams`: title, text and the words on the strips of the game jams (`until` with `{date}`, `game`, `rooms`, `roomTicks`, `loops` and `loopTicks` with `{count}`, `more`). The jams themselves come from the admin page Game Jams, the section only shows while one of them is meant for the landing. See [the strips on the landing](../frontend-jams/part-1.md#the-strips-on-the-landing).
- `stories`: customer quotes (`quote`, `name`, `role`, `studio`).
- `pricing`: title, labels (`popular`, `monthly`, `yearly`, `perMonth`, `perYear`), `trial` template with `{time}`, `{price}`, `{every}`, unit words (`day`, `days`, `week`, `weeks`, `month`, `months`), the buttons `free` and `choose` (with `{plan}`), and `plans`: `PlanWords`, only what the admin wrote in place of the words of a plan (`name`, `note`, `action`, `perks`), found by its name. The cards themselves come from the plans of the server, see `plan-cards.ts`; prices and trials come from Paddle when payments are on.
- `faq`: title and `items` of `{ question, answer }`.
- `closing`: title and button.
- `footer`: `note` and `credit` (art credits).

#### `type SectionId`
`keyof LandingContent`: one of the section names above. Used for `sectionOrder` and by the admin editor.

#### `type StoredContent`
`Partial<Record<Language, Partial<LandingContent>>>`: what the admin keeps. For each language, only the parts that were changed. `Language` is `"en"` or `"tr"` from `@/lib/i18n`.

#### `const english` (private)
The full default English `LandingContent`. Facts worth knowing, all taken from the values in the file:
- `stats.visible` is `false`, `stories.visible` is `false`, `marquee.games` is `[]`, `demos` has one item, Inkpop (Android, Godot, 2 to 8 players, with an APK download link on `ansekai.dev`).
- `engines.items` lists Web (npm `@ansekai/web`), Godot (AssetLib), Unity (Package Manager from git URL), all `status: "ready"`, and Unreal with `status: "soon"` and empty install and link.
- Pricing plans: an empty list. No plan, price or limit stands in this file, `perksOf` in `plans.ts` writes them from what the server says.
- Marketing numbers (engine gauges 1.84M HTTP requests a second, 4M UDP packets a second, 4.6 µs; files 23K writes a second, 390 MB/s, 18,524 answered writes; testing 150M+ and 124K) are just text in this file. Nothing here measures them. Where they came from is (unclear: the code has no source for them besides the footnote text).
- The physics text says Jolt Physics 5.3 and Box2D 3.1, up to 4096 bodies in a world. These are text only.

#### `const turkish` (private)
The same structure in Turkish. Same flags (stats and stories hidden), same demo. Some Turkish number formats differ on purpose (`1,84M`, `4,6 µs`, `18.524`). The fact that `kumi.mistake` stays in English-like form ("Value bir değer bekliyor") is as written in the code.

#### `export const defaultContent: Record<Language, LandingContent>`
`{ en: english, tr: turkish }`. Used by `landingContent` here and by `admin-panel.tsx` (the admin editor shows defaults and computes what changed).

#### `export const sectionOrder: SectionId[]`
The order the sections appear on the page and in the admin editor: seo, nav, hero, stats, highlights, quickstart, jams, marquee, world, worlds, games, features, rooms, physics, kumi, connections, panel, network, engine, files, testing, developers, engines, demos, stories, pricing, faq, closing, footer. Every key of `LandingContent` should be in this list, otherwise the admin cannot edit it in order (unclear: the code does not check this automatically).

#### `function isObject(value)` (private)
Type guard: true for a non-null object that is not an array. Used by `merge`, `changedFrom` and `landingContent`.

#### `function merge<Value>(base, stored)` (private)
Puts saved text on top of a default. Rules:
- If both are plain objects: copy the base, then for every key of the base, recurse with `stored[key]`. Keys that exist only in the stored object are dropped (only base keys are walked). This means a field removed from the code disappears from old saved data, and a field added to the code shows its default.
- If the base is an array: use the stored value if it is an array, else the base. Arrays are replaced whole, never merged item by item.
- Otherwise: use the stored value only if its `typeof` equals the base `typeof`, else the base. So a number cannot replace a string. `undefined` fails that test and falls back to base.
Example: base `{ hero: { title: "A", text: "B" } }`, stored `{ hero: { title: "X" } }` gives `{ hero: { title: "X", text: "B" } }`.
Edge: a stored `null` for a string field is ignored (typeof object vs string).

#### `export function changedFrom(base, value)`
The reverse of merge. Returns only what differs from the default, or `undefined` if nothing differs.
- Both objects: walk the keys of `value`, recurse, keep non-`undefined` results, return the small object or `undefined` if empty.
- Otherwise: compare with `JSON.stringify`; equal gives `undefined`, different gives `value`.
Why: so a default text that is improved later still reaches sites that never touched it. Arrays are compared as whole (one changed item stores the whole array). Called by `app/[admin]/admin-panel.tsx` when saving.
Edge: `JSON.stringify` compares key order; two objects with the same data in a different key order count as changed (only matters for non-object compare, since objects are recursed).

#### `export function landingContent(language, stored)`
The one function pages call. `stored` is `site.content` (type unknown, from the backend). If it is a plain object, it takes `stored[language]` and merges it onto `defaultContent[language]`; otherwise it returns the plain default. Callers: `app/page.tsx`, `app/robots.ts`, `app/llms.txt/route.ts`, `app/share-image/route.tsx`, `app/[admin]/admin-panel.tsx`, and `listing.ts` (`listed`). No side effects.

### `frontend/src/lib/legal.ts` — terms, privacy policy and refund policy in English and Turkish

Holds the text of three legal pages and a function that fills in who sells. The admin sets the seller's details; the text has placeholders `{name}`, `{address}`, `{email}`, `{country}` and `{site}` (the domain). The backend stores which version a user accepted and has the same version string.

#### `export const legalVersion`
`"2026-12-29"`: the day of the last change to the legal text. The comment says the backend keeps it with every acceptance and has the same one. If you change the legal text, change this date, and change the backend copy too (unclear: where exactly the backend keeps it; this file only says it "has the same one"). Used by `components/legal/legal-page.tsx`.

#### `export type LegalDocument`
`"terms" | "privacy" | "refunds"`.

#### `export type Legal`
`{ name?, address?, email?, country? }`: seller details, all optional. Comes from `Site.legal`.

#### `type Section`, `type Text` (private)
`Section` is `{ heading, paragraphs[] }`. `Text` is `{ title, lead, sections[] }`.

#### `export const legalPaths`
Map from document to URL path: `/terms`, `/privacy`, `/refunds`. Used by the home page, the admin legal editor, the sitemap part route (`app/sitemaps/[name]/route.ts`), `llms.txt` and `components/legal/legal-links.tsx` and `legal-page.tsx`.

#### `const english` and `const turkish` (private)
`Record<LegalDocument, Text>` for each language. What they say, in short (read from the text, not a legal opinion):
- Terms: ten sections (who we are, the service, your account, plans and payment, refunds, acceptable use, your games and player data, liability, ending, changes and law). Mentions: rooms live in memory and 24 hours at most; Paddle.com is Merchant of Record; the use a plan includes a month is shown with the plan, no plan or amount is named here; overage only up to limits the user sets, charged weekly once above one dollar; mails from an address of ours are use too, and may only go to players who expect them; moving plan means cancel and buy new.
- Privacy: nine sections in English. Turkish has ten (it adds "collection method") and its title also names KVKK (the Turkish data law) and GDPR. Account data kept until 30 days after closing; no ad or tracking cookies. Among who receives data is Amazon Web Services, for the mails games send from an address of ours.
- Refunds: four sections, 14 days full refund on the first payment, renewals and overage not refunded except where law requires.
Because the two languages are separate texts, a change in one must be copied by hand to the other.

#### `const texts`
`Record<Language, Record<LegalDocument, Text>>` joining the two.

#### `const missing`
The visible fallback when a seller detail is empty: `"[set on the admin side]"` (en) and `"[admin panelinden doldurulacak]"` (tr).

#### `export function legalText(language, document, legal, site)`
Returns a `Text` with placeholders filled. For each of name, address, email, country it uses the trimmed value or the `missing` text, so an unfilled page shows plainly and never goes live unnoticed. `site` is the domain. The private `fill` replaces `{name|address|email|country|site}` with a regex. Only `lead` and paragraphs are filled; `title` and headings are copied as is. Pure function. Callers: `components/legal/legal-page.tsx`, `app/[admin]/admin-legal.tsx` (preview) and `lib/i18n.ts`.
Edge: a placeholder with another name would stay as written.

### `frontend/src/lib/listing.ts` — what Paddle sells, and whether search engines may list the site

Small file, two tiny jobs, uses the backend.

#### `export type PublicOffers`
Either `{ enabled: false }` (payments are off) or `{ enabled: true; intervals; offers }`. `intervals` says per plan which billing intervals exist; `offers` is the price table or `null`. The types `Intervals` and `Offers` come from `@/lib/billing`.

#### `export async function publicOffers(client)`
GET `{backendUrl}/api/billing/offers` with `backendHeaders(client)` and `cache: "no-store"`. Returns the JSON on success, or `null` on a non-OK answer or any error (never throws). The visitor goes along because a site that is not public answers only this machine. Callers: `app/page.tsx` and `app/llms.txt/route.ts`.

#### `export function listed(site)`
True only when `site.public && site.landing && landingContent(site.language, site.content).seo.visible`. In plain words: search engines and AI models see the site only if it is public, has its landing page, and the admin left it listed. Callers: `app/page.tsx`, `app/robots.ts`, `app/llms.txt/route.ts`, `app/sitemap.xml/route.ts`, `app/sitemaps/[name]/route.ts`.

#### `export function monthlyPrice(plan, offers)`
Returns `{ amount, currency }` for one plan per month in dollars. If payments are on and there is a month offer for that plan, it is `cents / 100` with the offer currency. Otherwise the price of the plan itself, currency `"USD"`.

#### `export function plansOnShow(site, offers)`
The plans a visitor can have, the cheapest first: `site.plans`, and while payments are on no paid one without a code of Paddle, it would lead nowhere. The landing, the data for search engines and `llms.txt` all show these.

### `frontend/src/lib/markdown.ts` — turns docs Markdown into safe HTML

The docs pages are written in Markdown in the admin Docs tab. This file builds one `Marked` instance (from the `marked` library, GitHub-flavoured Markdown on) with safe renderers. Raw HTML is shown as text, and links and images may only go to safe places.

#### `function escape(text)` (private)
Replaces `& < > " '` with HTML entities. Used by all renderers. (Another `escape` with fewer characters lives in `sitemaps.ts`.)

#### `function safeSrc(src)` (private)
Allows an image source that starts with `http:` or `https:`, or that has no scheme before the first `/`, `?` or `#` (a path of the site). Everything else, such as `javascript:`, becomes `"#"`.

#### `function safeHref(href)` (private)
Allows `http(s):`, `mailto:`, `#`, paths starting with `/`, `./`, `../`, and bare words like `page` or `page#x`. Anything else becomes `"#"`.

#### `const markdown` (private)
The `Marked` instance. Custom renderers:
- `html`: returns the raw HTML escaped, so it appears as text.
- `image`: builds `<img src alt title>` with every value escaped. The comment explains why: the default wrote the alt text as it came, and a quote in it closed the attribute so the rest became attributes like `onerror`.
- `link`: parses the inner tokens with `this.parser.parseInline` and builds `<a href>` with a safe href.

#### `export function renderMarkdown(text)`
`markdown.parse(text, { async: false })` as a string. Synchronous. Caller: `app/[admin]/docs-editor.tsx` (preview). Note: it does not add `rel` or `target` to links.

#### `export function renderInline(text)`
The same for one line (`parseInline`), without a paragraph around it: a cell of a table, an entry of a list. Caller: `components/pages/article.tsx`.

### `frontend/src/lib/metrics.ts` — types and number formatters for the charts

#### `export type MetricSeries`
`{ resolution, span, points }`: the points of the server or a game as `/api/admin/metrics` and `/api/game/metrics` return them; times are in seconds. `MetricPoint` comes from `components/metric-chart`.

#### `export type MetricRange`
`"1h" | "24h" | "7d" | "30d" | "90d"`.

#### `export function count(language)`
Returns a function that formats a number compactly with `Intl.NumberFormat` (`notation: "compact"`, at most 1 decimal), for example 1500 gives `1.5K`. Note it returns a formatter; you call `count("en")(1500)`.

#### `export function milliseconds(value)`
At 1000 or more: seconds with one decimal (`1.2 s`). Below that: one decimal if between 0 and 10 exclusive (`3.5 ms`), else rounded (`42 ms`).

#### `export function percent(value)`
One decimal when between 0 and 10 exclusive (`4.5%`), else rounded (`87%`). It does not multiply by 100.

#### `export function bytes(value)`
Divides by 1024 up to TB, units `B KB MB GB TB`. One decimal if the number is below 10 and the unit is not bytes (`1.5 KB`), else rounded. Negative values stay in `B`.
Callers of these: the admin metrics page and many panel pages (usage, cache, activity, loops, storage...).

### `frontend/src/lib/modules.ts` — the option lists of module settings

The panel shows a menu of "modules" for each game and a settings page for each. This file is the one place where the ids, labels and help texts live. The types (`ModuleMode`, `BrowserMode`, `ModuleEncryption`, `ModuleKeyExchange`, `ModuleToken`, `ModuleDelivery`, `DataAccess`, `RealtimeAccess`, `StorageAccess`) are imported from `@/lib/auth`, so the ids here must match what the backend accepts.

#### `export const moduleGroups`
Three menu parts: `auth` (Auth), `storage` (Storage), `server` (Server). A module names the group it sits in.

#### `export const gameModules`
The menu of a game. Each entry: `id`, `label`, `path`, `group`, `deliveries` (which delivery types it may choose), optional `streams`, optional `httpOnly`. A comment explains: a module that streams (the bytes of files) takes no TCP or UDP; one that is only HTTP shows no choice of connection. Entries in order:
- `auth` Authentication, `/auth`, reliable and reliable_unordered.
- `data` Player Data, `/data`.
- `realtime` Realtime Database, `/realtime`.
- `storage` Files, `/storage`, `streams: true`.
- `cache` Cache, `/cache`.
- `content` Content, `/content`, only `reliable`, `httpOnly: true`.
- `plugins` Plugins, `/plugins`.
- `loops` Loops, `/loops`, no deliveries (empty list).
- `rooms` Rooms, `/rooms`, empty.
- `worlds` Worlds, `/worlds`, empty.
- `mail` Mail, `/mail`, empty.
"Every new module adds a line here."

#### `export const modes`
Connection modes with help text: `http`, `websocket`, `webtransport`, `tcp`, `udp`.

#### `export const browserModes`
What a browser uses instead of TCP/UDP (it cannot open them): `webtransport` and `websocket`.

#### `export const encryptions`
`chacha20_poly1305` (default, fast everywhere), `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv` (safe if a nonce repeats), `aes_128_gcm_siv`, `aria_256_gcm`.

#### `export const keyExchanges`
`tls` (key travels inside TLS), `ml_kem_512`, `ml_kem_768` (recommended balance), `ml_kem_1024`.

#### `export const tokenTypes`
`opaque` (default, safe), `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`.

#### `export const deliveries`
`reliable`, `reliable_unordered`, `sequenced` (only newest counts), `unreliable`.

#### `export const dataAccess`
Player Data access: `private`, `public`, `server` (player only reads; for gold, ranks).

#### `export const realtimeAccess`
`public`, `players`, `shared`, `server`.

#### `export const storageAccess`
Files access: `private`, `players`, `public`.

#### `export const authMethods`
Sign-in methods with a `ready` flag: `email_password`, `google`, `guest`, all `ready: true` now. A comment says methods that are not ready show in the list but cannot be added. Used by `auth/sign-in-methods.tsx`.
Other users of this file: `game-menu.tsx`, `module-settings.tsx`, `connection-settings.tsx`, `token-settings.tsx`, `data-settings.tsx`, `realtime-settings.tsx`, `storage-settings.tsx`, `file-browser.tsx`, and the auth page.

### `frontend/src/lib/pages/`: engine pages, comparisons and guides

The 19 pages under `/engines` (3), `/compare` (7) and `/guides` (9). English only and the same for everybody, not edited by the admin. How they look is in `components/pages/`.

#### `index.ts`
`pages` is the list. A `PageInfo` has `path`, `group`, `label` (short text of a link), `title` (the whole `<title>`, 60 letters at most), `heading`, `description` (120 to 155 letters) and `updated`. `pagePaths` is the set of the paths, `pageGroups` the three groups in order, `groupNames` their names in both languages. `siteAddress` and `docsAddress` are the addresses of the original. The canonical and `llms.txt` name it on every server, the sitemap lists these pages only on `siteAddress` itself. The proxy imports this file with every request, so no content belongs in it.

#### `types.ts`
`PageContent` is what a page says: `answer`, `sections` with their `Block`s (text, list, steps, table or code), `questions`, `related` (paths of the list), `sources` and `checked`, the day facts and prices of others were read. `CodeLabel` are the names a code window may have. Texts, entries of lists, cells and answers are Markdown of one line, code is shown as it is.

#### `content/<slug>.ts` and `content.ts`
One file for each page, and `pageContent`, the map from path to content. Only `components/pages/article.tsx` imports the map. Prices and limits of Ansekai stand in these texts too, as fixed text: change them by hand, and `namedPlans` in `pages/index.ts` with them. The page Plans of the admin side says when a plan is no longer sold for the price that stands there.

#### `worlds.ts`
Every page has a place of its own. A `World` has the name of its wide picture (`scene`), what it shows (`alt`) and three colors taken from it: `words` for the headline in the sky, `accent` (white text stands on it, and it is text on white) and `soft`. Three fields are optional:

- `choices`: the closer pictures of a comparison, `ours` and `theirs`, the second one in the order of the page.
- `flags`: the picture has two sides, Ansekai is what lies on the left and the other one what lies on the right. The page writes both names on it.
- `view`: one closer picture that stands above the section with the heading `before`.

A closer picture is a `View` (`file` and `alt`). No picture stands on two pages, only the cards that lead to another page show the place it has. The files are in `public/worlds/`: `<scene>.webp` is 2400 pixels wide, `<scene>-small.webp` 1280, `<scene>-phone.webp` is upright. `public/worlds/CREDITS.md` says where they come from.

`worldOf(path)` gives the world of a page, `article.tsx` and the sitemap ask it. A page without one throws, so the build stops and says which path it is.

### `frontend/src/lib/paddle.ts` — loads Paddle.js and shares its events

Paddle.js is the checkout of Paddle shown in the page. It takes the card, so no card ever reaches this site or the backend. It is loaded only from `https://cdn.paddle.com/paddle/v2/paddle.js`, as Paddle asks, and initialized once.

#### `export type CheckoutTotals`
`{ subtotal, tax, total }` in the units of the currency.

#### `export type PaddleEvent`
`{ name?, data? }` where data may hold `currency_code`, `totals`, `recurring_totals` and `items[].trial_period` (`{ interval, frequency }` or null). The totals come from `checkout.loaded` and `checkout.updated`.

#### `export type CheckoutOptions`
Two forms. First: `items` (priceId, quantity), `customer` (id plus address with `countryCode` and optional `postalCode`), `customData`, `settings`. The backend makes the customer; the page gives country and postal code so Paddle opens straight at payment. Second: `transactionId` plus `settings`, used by a balance top-up where the backend already made the transaction (amount and customer are inside it).

#### `type Paddle` (private) and `declare global Window.Paddle`
Describes the part of the Paddle object used: `Environment.set("sandbox"|"production")`, `Initialize({ token, eventCallback })`, `Checkout.open(options)`, `Checkout.close()`. `window.Paddle` is optional.

#### `const scriptUrl`, `const listeners`, `let loading`
The CDN address; a `Set` of event listeners; and the cached promise (so the script loads once).

#### `export function loadPaddle(environment, token)`
Returns a promise of the Paddle object. It uses `loading ??=` so a second call returns the same promise (note: later calls with a different token or environment are ignored). First it takes `?_ptxn=` out of the address of the page (`dropTransaction`): Paddle.js opens the transaction it names as soon as it starts, so a link with the payment of somebody else would stand over the checkout an account asked for. Steps: if `window.Paddle` already exists, run `ready`; else add a `<script async>` tag to `document.head`. `ready` rejects with `Paddle.js didn't load` if `window.Paddle` is missing, sets the sandbox environment when asked, calls `Initialize` with the token and an event callback that forwards every event to all listeners, then resolves. On script error it resets `loading = null` (so a retry is possible) and rejects. Browser only. Callers: `checkout-form.tsx`, `balance-view.tsx`, `pay/pay-form.tsx`. Tested in `paddle.test.ts`.

#### `export function inlineCheckout(frame)`
The settings of a checkout inside the page, in the element with the class `frame`. Nobody changes the customer there (`allowLogout: false`).

#### `export function onPaddleEvent(listener)`
Adds a listener and returns a function that removes it. Use it in a `useEffect` and return the remover.

### `frontend/src/lib/ping.ts` — measure the ping from this browser to a server

#### `const pingRounds`
`3`: the best of three rounds, after one extra request that opens the connection.

#### `export async function timePing(probe)`
`probe` is a server address. It fetches `{probe}/api/network/ping` once (not counted, opens the connection), then 3 times measuring with `performance.now()`. If any measured answer is not OK it returns `null`. It returns the smallest time rounded, at least 1 (ms). Any error returns `null`. Network side effect only. Callers: `games-panel.tsx` and `room-regions.tsx`. Different from `use-regions.ts`, which uses 5 rounds and a median.

#### `export function speedOf(ping)`
`"fast"` below 80 ms, `"ok"` below 180, else `"slow"`. Used to pick a colour.

### `frontend/src/lib/plan-cards.ts` — the cards of the landing

Name and price of a card always come from the plan. The admin can write the note, the button and the perks in other words, field by field.

#### `cardsOf(words, plans, language)`
The cards for these plans: `{ id, name, cents, featured, note, action, perks }`. An empty field is written from the plan, the perks by `perksOf`.

#### `editableWords(stored, plans, language)`, `sameName(one, other)`
What the editor of the landing works on: only the words the admin really wrote, and at the end those of a name no plan has. Words belong to a plan by its name, in any case.

Older versions kept a whole card once one word of it changed, so words of ours can stand in the database as if the admin wrote them. `oldNotes`, `oldPerks`, `isOldAction` and `areOldPerks` (private) know them and count them as empty, else a card would stay on old numbers.

### `frontend/src/lib/plans.ts` — plans, and their texts written from the limits

The plans come from the server, only the free one has a fixed id (`freePlan`, `"solo"`). No text names a number the server doesn't hold. Pure functions with only a type import, so `plans.test.ts` tests them with node alone.

#### `type Plan`, `type PlanLimits`, `type OwnPlan`
`Plan`: `id`, `name`, `note` in both languages, `cents` a month, `featured`, `sold`, `limits`. In `PlanLimits` a null for `games` and `mailAccounts` means no limit. `OwnPlan` is what an account hears of its own plan, also when nobody can buy it any more.

#### `perksOf(plan, language, mails)`, `statsOf(plan)`
The lines on a card, one for each limit, in English or Turkish; `mails` adds the mails a day from an address of ours where games can have one. `statsOf` has the same in numbers, six rows for the payment page.

#### `byPrice(plans)`, `planName(plans, id)`, `ownPlan(user, sold)`, `columnsFor(count)`
The cheapest first; the name of a plan, or its id when no plan has it; the plan of an account with its limits, also from a server that doesn't send `planInfo` or its limits yet, then they come from the list of the site; and how many cards stand in a row, so two to eight plans leave no lonely card.

#### `numberText`, `sizeText`, `dollarsText`, `runsText`
Numbers, sizes (a gigabyte is a thousand megabytes), dollars and plugin runs as people read them, in both languages.

### `frontend/src/lib/came-from.ts` — which link somebody came with

#### `export function cameFrom(): string`
The label in the address the site was opened with, like `news` of `/?from=news`: 1 to 32 letters a to z, digits and minus, else empty. The first one counts and stays in a variable of the page, so it survives a click to another page of the site and is gone with the tab. Nothing is written into the browser. A page that opened in a tab of its own finds it in `document.referrer` when that is a page of the same site. `components/site/remember-link.tsx` in the root layout asks for it once at the start, `auth-form.tsx` sends it along with a sign up and with the way to Google. `proxy.ts` keeps it when `/` leads to `/login`. Test: `came-from.test.ts`.

### `frontend/src/lib/return-to.ts` — where a sign in goes on to

After sign-in, the site may send a person on to the consent page of a program (OAuth, see `/connect`), to the page of a game jam or to the game jams of the panel. Only these are allowed, otherwise a link could send people to any page.

#### `export const returnKey`
`"ansekai-return"`: the sessionStorage key.

#### `export function safeReturn(value)`
Returns the value only if it is exactly `/connect?request=` with a UUID-shaped id, `/jam/<name>` with or without `?code=`, or `/dashboard/jams` with or without `?jam=` and `&code=`, else `null`. Name and code have the shapes of `lib/jams.ts`. Handles null/undefined. Callers: `login/page.tsx`, `auth-form.tsx`.

#### `export function invitation(value)`
The jam and its code out of such an address, for a sign up that came with the link of a jam. `null` without a code.

#### `export function keptReturn()`
Looks at what is kept and leaves it there: a sign in that failed at Google comes back without it in the address.

#### `export function takeReturn()`
Reads the key from `sessionStorage`, validates with `safeReturn`, removes the key, returns the value or `null`. "Taken once". Wrapped in try/catch (storage may be blocked) and returns `null` on error. The comment says it is kept in the tab while the sign in goes through Google and back. Callers: `auth-form.tsx`, `components/motion/return-after-sign-in.tsx`.

### `frontend/src/lib/site-data.ts` — pictures, chart numbers, code samples

Things the landing keeps in code (not editable by the admin). Words are in `landing.ts`.

#### `export const siteDescription`
What Ansekai is in two sentences: the default description of the landing (`landing.ts`), of the root layout, and the first sentence alone on the share image.

#### `export const pictureAlt` and `export type Picture`
What each character shows (`dragon`, `robot`, `mage`, `engineer`, `inkpop`) in English and Turkish, for screen readers and search engines. It belongs to the picture and not to the words of the admin. The dashboard takes the English ones, like its texts around them. The scenes behind the headline have their texts in `hero.ts`, the pictures of the pages in `pages/worlds.ts`.

#### `export const crew`
Four character cards: `picture` (the key of its alt text), image path in `/characters/*.webp` (dragon, robot, mage, engineer), width 720, height 900 and a `tone` colour. The titles and texts of the cards are words of `landing.ts` (Action, Adventure, RPG, Survival). Used by `app/page.tsx` (and its CSS).

#### `export const panelGames`
Four fake games with player counts (Ashen Pact, Neon Drift 9, Hollow Keep, Orbit Tactics) for the picture of the panel. Not real data.

#### `export const panelChart`
24 numbers (38 up to 100 and down to 66) for the small chart in the panel picture.

#### `export const codeSamples`
Two tabs, `TypeScript` and `Luau`, each with `label` and `code`. The TypeScript one uses `createClient`, `auth.login`, `rooms.match("duel")`, `rooms.join`, `room.on("state")`, `room.input`. The Luau one uses `ansekai.on("join")`, `ansekai.room.state.set/get`, `ansekai.on("message")`, `ansekai.history.raycast` (lag-compensated), `ansekai.room.broadcast`. Shown by `components/site/code-tabs.tsx`. These are display strings; they are not compiled or tested here, so they can drift from the real SDK (unclear: no test links them).

### `frontend/src/lib/site-fetch.ts` — ask the backend about the site and the admin state

Kept apart from the helpers of pages: the proxy (`proxy.ts`) runs it before any page and cannot read their headers. No `server-only` import, so it can run anywhere on the server side of Next.

#### `export type Site`
What `/api/site` returns: `setup` (first-run wizard needed), `local` (request came from the machine the server runs on), optional `setupToken` (the setup asks for the code `install.sh` printed), `language`, `public`, `landing`, `signIn`, `signUp`, `content` (the stored landing changes), optional `hero` (`SavedHero` of `hero.ts`: the order and the scenes behind the headline that are shown), `role` (`"main"` or `"node"`; a node has no site, every page is missing), and optional `unlimited` (all limits lifted, no plans to buy), `preRegistration` (a sign up leaves a request the admin lets in), `planRequests` (accounts may ask the admin for a plan with a form), `readyMail` (games can write to their players from an address of ours), `docsUrl` (empty hides the docs link), `legal` (seller details), `plans` (those that are sold; a server from before them says nothing).

#### `export const backendUrl`
`process.env.ANSEKAI_BACKEND_URL` or `http://127.0.0.1:4000`.

#### `export function backendHeaders(client)`
If `client` (the visitor address) is set, returns `x-ansekai-frontend` (the secret from `ANSEKAI_FRONTEND_SECRET`, empty string if unset) and `x-ansekai-client`. If `client` is null returns `{}`. The comment: the backend believes the visitor a panel request names only with the secret `install.sh` wrote for this machine; a request without a visitor (like `next start` without `server.mjs`) sends neither and counts as a stranger, never this machine. Also imported by `lib/auth.ts` and `listing.ts`.

#### `export const fallbackSite`
`{ setup: true, local: false, language: "en", public: false, landing: false, signIn: false, signUp: false, content: {}, role: "main" }`. The closed site used when the backend can't be reached. Note `setup: true` here.

#### `export async function fetchSite(client)`
GET `/api/site`, no cache. Not OK or error: `fallbackSite`. Otherwise merges `fallbackSite` with the JSON (so missing fields stay closed) and checks `language` with `isLanguage`, else `"en"`. A closed site only tells a stranger that it is closed. Callers: `site.ts`, `proxy.ts`, `share-image/route.tsx`.

#### `export async function adminState(path, cookie, client)`
GET `/api/admin/state` with the request `cookie`, header `x-ansekai-admin: path` (the hidden admin path) plus `backendHeaders`. Returns `AdminState`, `LockedState`, or `null` on any failure. "The admin side answers only the admin that knows its path, anything else is a missing page." Callers: `proxy.ts` and `[admin]/admin-page.tsx`, the server component every admin page draws.

#### `export type AdminState`, `export type LockedState`
`AdminState`: `Site` plus `adminPath`, `region`, `nodeName`, `nameLocked`, optional `heartbeatUrl`, `secondStep` (false: the admin sets the second step up first) and `gate` (does this server ask for the codes). Its `plans` are all living ones, also those nobody can buy any more. `LockedState` is all a session hears that didn't open the admin side yet: `locked: true`, `needs` (what is missing of `password`, `second` and `mail`), `email` with only its first letter, `language` and `adminPath`.

#### `export type PaymentLink`, `export async function fetchPaymentLink(id, cookie, client)`
GET `/api/billing/link?id=` for the page `/pay`. The state is `open` (with the environment, the token of the checkout, the account as `o•••@example.com` or null, and whether it is the one that is signed in), `paid`, `canceled`, `off` (payments are off), `gone` (no payment of this site) or `busy` (no answer, or too many ask). Never throws. `getPaymentLink(id)` in `site.ts` calls it with the headers of the request.

#### `export type NetworkMember`
What gossip (the message exchange between servers) heard of a member: `name`, `role`, `region`, `joinedAt`, `status` (`alive`/`suspect`/`dead`/`unknown`), `lastSeen` (milliseconds, 0 means never), `software` (build it runs), `protocol` (`[number, number]` or null; formats it reads; software and protocol are empty until it said so), `peerPort`, `update` (`{ deadline, rooms }` or null: a member taking a new release gets no new rooms, existing rooms end by the deadline in ms), `signs` (signs with a key of its own that the main signed into its certificate; a member from before only has the key of gossip), `takesGames` (new games of its region open on it) and `games` (how many live there).

#### `export type PeerTransport`
`"http" | "tcp" | "quic"`.

#### `export type TransportCounts`
`{ calls, fellBack, averageUs }`: what the calls of this server to other members did on each transport since it started.

#### `export type NetworkInvite`
`{ id, name, expiresAt }`: a join code that is still good. A code itself is only shown once, when it is made.

#### `export type NetworkState`
`network`, `invites` (a list of `NetworkInvite`), `name`, `members`, `format` (what the network speaks now), `newestFormat` (what this build could speak if every member read it), `transport`, `transports` (a record of `TransportCounts` per transport).

#### `export async function adminNetwork(path, cookie, client)`
Same as `adminState` but GET `/api/admin/network`, returns `NetworkState` or `null`. Caller: `[admin]/network/page.tsx`.

### `frontend/src/lib/site.ts` — the page-side version of `fetchSite`

Starts with `import "server-only"`, so a client component importing it fails the build. It re-exports `fallbackSite`, `fetchSite` and `Site` from `site-fetch.ts`.

#### `export async function getSite()`
Reads the `x-ansekai-client` header (put there by the custom server) with `headers()` from `next/headers` and calls `fetchSite`. Used by most pages and layouts.

#### `export async function siteOrigin()`
`originOf(await headers())`: the address the site was opened on.

#### `export function originOf(list)`
Builds `proto://host`. Host is `x-forwarded-host`, else `host`, else `localhost:3000`. Protocol is `x-forwarded-proto`, else `http` when the host looks local (starts with `localhost`, `127.`, `[::1]` or an IPv4 number) and `https` otherwise. Used by `share-image/route.tsx` directly (it has a `Headers` object). Links that leave the page, like a shared card, need the full origin.
Trap: the "local" regex treats any plain IPv4 address as local, so an IP-only public site would get `http` unless the proxy sets `x-forwarded-proto`.

### `frontend/src/lib/sitemaps.ts` — hand-written sitemaps

Next only makes flat sitemaps, so the index and its parts are written by hand.

#### `export function xml(body)`
Returns a `Response` with the XML header line plus `body`, `Content-Type: application/xml; charset=utf-8` and `Cache-Control: public, max-age=60`.

#### `export function escape(text)`
Escapes `& < > "` for XML (not the apostrophe).

#### `export const sitemapParts`
`["pages", "jams", "legal"]` (readonly tuple); the index names each part, `jams` only while the landing names a game jam.

#### `export type SitemapPart`
Union of those names.
Callers: `app/sitemap.xml/route.ts` (index) and `app/sitemaps/[name]/route.ts` (parts).

### `frontend/src/lib/starter-code.ts` — what a new script starts with

Strings used to fill the editor when a game owner makes a new plugin, loop or room template.

#### `export function pluginStarter(name)`
Returns Luau that registers `ansekai.rpc("<name>", function(ctx, params) ... end)`, logs `ctx.player` and returns `{ ok = true }`. The comment at the top says how to call it: `ansekai.plugins.call("<name>", { ... })`. The name keeps two plugins from offering the same function. The name is put in as is, with no escaping (a name with a quote would break the Luau; the name rules are (unclear: not checked here)). Caller: `plugins/plugin-list.tsx`.

#### `export const loopStarter`
Luau with `ansekai.start(function(ctx) ... end)` (logs `ctx.rate`) and `ansekai.tick(function(ctx, seconds) ... end)`, plus a counter variable that stays between ticks until the loop stops. Caller: `loops/loop-list.tsx`.

#### `export const roomStarter`
Luau for a room: `scores` table (one copy per room), handlers `ansekai.on("join")`, `ansekai.on("message")`, `ansekai.on("leave")`, and an empty `ansekai.tick`. Uses `ansekai.room.broadcast`. Caller: `rooms/room-list.tsx`.

### `frontend/src/lib/use-regions.ts` — React hook: regions of the network with this browser's pings

Marked `"use client"`. Used by `components/site/network-status.tsx`, `server-browser.tsx` and similar.

#### `type Region` (private)
`{ name, servers, healthy, probe }` as the server tells it. `probe` is a server of that region to ping; `null` means the server of this site itself (the comment says empty is the server of this site; the code then skips measuring and leaves ping null).

#### `export type MeasuredRegion`
`Region` plus `ping` and `jitter` (both `number | null`).

#### `const rounds`
`5`.

#### `async function measure(probe)` (private)
Fetches `{probe}/api/network/ping` up to 5 times in a row, timing each. A non-OK answer or error stops the loop. The first time is thrown away when more than one exists (it also opens the connection). `ping` is the median of the rest, rounded; `jitter` is the average absolute difference between neighbouring times, rounded (null if only one time). No times gives `{ null, null }`.
Example: times after drop `[20, 24, 22, 26]`: median 23, differences 4, 2, 4, jitter 3.

#### `let regions`, `let listed` (module variables)
Cached promises: "Asked once for the whole page, every part of it that shows regions shares the answer". They live as long as the page (never refreshed until reload).

#### `function list()` (private)
GET `/api/site/regions` (no cache), takes `body.regions`, adds `ping: null, jitter: null`. On any error resolves to `[]`.

#### `function measured()` (private)
Takes `list()`, measures every region in parallel (`Promise.all`; regions with `probe === null` get null results), and sorts by ping ascending, with `null` last (`Infinity`).

#### `export function useRegions()`
Returns `MeasuredRegion[] | null`. Null while nothing came. On mount it starts both: when the list arrives it sets state if still empty (so names show first), when measuring ends it sets the sorted measured list. A `gone` flag avoids setting state after unmount. Side effects: network calls, once per page load. Edge: failures produce an empty array, not null, so the UI must handle "no regions".

### `frontend/src/lib/world-file.ts` — read and write the file of a world

The world file is described in `docs/worlds.md`: the four letters `AWLD`, a format number, the JSON of the bodies and of its moving objects, then binary data. The server already checked every number before it kept the file, so this code only reads it to draw it and does not validate deeply.

#### `export type WorldShape`
One of: `box` (`halfExtents`), `sphere` (`radius`), `capsule` or `cylinder` (`radius`, `halfHeight`), `convex` (`points` Float32Array), `mesh` (`vertices` Float32Array, `indices` Uint32Array), `heightfield` (`size`, `scale`, `samples` Float32Array).

#### `export type WorldBody`
`name`, optional `motion` (`"dynamic"` or `"kinematic"`; a still body has none), optional `key`, optional `mass` (kilograms of a moving object), `position` (3 numbers), `rotation` (quaternion of 4 numbers), `shape`.

#### `type Part` (private)
`{ offset, count }`: where binary data sits after the JSON.

#### `export function readWorld(buffer)`
Layout read: bytes 0-3 magic `AWLD`, bytes 4-7 format number as little-endian uint32 (must be 1), bytes 8-11 JSON size, then the JSON text, then padding to a multiple of 4, then binary data. If the buffer is shorter than 12 bytes, the magic is wrong or the format is not 1, it throws `not the file of a world`. It parses the JSON, finds the data start as `ceil((12 + size) / 4) * 4`, and has two private readers: `floats(part, per)` and `indices(part)`. They copy with `buffer.slice` so arrays are aligned whatever the offset. It reads `document.bodies` and `document.objects` (missing means none; objects without `motion` get `"dynamic"`). Each shape is turned into the typed form: convex reads `points` (3 floats each), mesh reads `vertices` (3 floats) and `indices` (uint32), heightfield reads `samples` (1 float each); other shapes pass through as they are. Result: static bodies first, then moving objects. `name` defaults to `""`, `rotation` defaults to `[0, 0, 0, 1]`.
Edge: bad JSON throws from `JSON.parse`; a missing `bodies` list would throw (`document.bodies` is spread without a default). Callers: `world-scene.tsx` and `world-editor.tsx`.

#### `export function writeWorld(bodies)`
Makes a file of primitives the way the panel editor saves it: no binary data, so JSON is the whole content. Still bodies go to `bodies`, bodies with `motion` go to `objects` with `key`, `motion` and `mass` (default 1). It adds `source: { engine: "panel" }`. The file is `AWLD`, format 1 (little endian), JSON length, JSON, padded with zero bytes to a multiple of 4. Returns a `Uint8Array`. Caller: `world-editor.tsx`. Note: only primitive shapes are meaningful; convex, mesh and heightfield bodies would be written without their binary data (their typed arrays do not serialize to the Part form), so the editor must only hold primitives (unclear: the code does not enforce this).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `legalVersion` | `"2026-12-29"` | Day of last legal text change; the backend keeps the same one with each acceptance |
| `backendUrl` | env `ANSEKAI_BACKEND_URL`, default `http://127.0.0.1:4000` | Where the Next server talks to the backend |
| `ANSEKAI_FRONTEND_SECRET` | env, default empty | Secret sent as `x-ansekai-frontend` so the backend believes the visitor address |
| `fallbackSite` | closed site | Used when the backend can't be reached |
| `pingRounds` (ping.ts) | 3 | Measured rounds after one warm-up request |
| `rounds` (use-regions.ts) | 5 | Rounds per region; first dropped; median is the ping |
| `speedOf` limits | 80 ms, 180 ms | fast, ok, slow |
| `returnKey` | `"ansekai-return"` | sessionStorage key for the post-login return |
| return patterns | `^/connect\?request=[0-9a-f-]{36}$`, `/jam/<name>` with or without `?code=`, `/dashboard/jams` with or without `?jam=` and `&code=` | The only pages a sign in may return to |
| `scriptUrl` (paddle.ts) | `https://cdn.paddle.com/paddle/v2/paddle.js` | Only place Paddle.js loads from |
| World file format | magic `AWLD`, version 1, little endian, 4-byte aligned data | See `readWorld` and `writeWorld` |
| `sitemapParts` | `pages`, `jams`, `legal` | Parts of the sitemap index |
| Sitemap cache | `public, max-age=60` | One minute |
| `legalPaths` | `/terms`, `/privacy`, `/refunds` | Legal page URLs |
| Plans named in the pages for search engines | Studio `$49`, Live `$299` | `namedPlans` in `pages/index.ts`, the only place with fixed prices |

## Things that bite

- Closed by default. If the backend is unreachable, `fetchSite` returns a closed site (`setup: true`, not public). Do not change the fallback to an open one.
- `backendHeaders` sends nothing when `client` is null. Pages without the header (for example `next start` without `server.mjs`) are strangers to the backend, even on the same machine.
- `site.ts` is `server-only`. Client components must import `site-fetch.ts` types only (type imports are fine) and never call `getSite`.
- `merge` walks only keys of the default. A field that is not in the default is lost on read. A new section must be added to the default of both languages, to `LandingContent` and to `sectionOrder`.
- Arrays (`steps`, `items`, `plans`, `perks`, `engines.items`...) are replaced whole by a stored array. If you add an item to a default list, a site that edited that list will not see it.
- `changedFrom` saves a whole array if one item differs. After you improve a default array, sites that touched it keep the old one.
- English and Turkish are two separate copies in `landing.ts` and in `legal.ts`. Keep them equal in meaning, and the same in structure.
- Plans, prices and limits come from the server. Only the texts in `pages/content/` name some as fixed text, nothing updates them.
- A server from before the plans sends no `site.plans` and no `planInfo`: the lists are empty then, no page may break on it.
- Changing legal text without changing `legalVersion` (and the backend's copy) means acceptances record the wrong version.
- `loadPaddle` caches the first call. A second call with another token or environment gets the first one's Paddle object.
- `markdown.ts` must stay strict: raw HTML escaped, `safeSrc` and `safeHref` allow-lists. Loosening them opens script injection in the docs.
- `starter-code.ts` `pluginStarter` puts the name straight into Luau text.
- `use-regions.ts` caches in module variables. Pings are not refreshed until the page reloads. A failed list is cached as `[]` too.
- `readWorld` copies binary data with `slice`; for big meshes that doubles memory briefly.
- `pages/worlds.ts`: `before` of a `view` has to be the heading of a section word for word, else the closer picture is left out without a message.
- `modules.ts` ids must equal the ids the backend and `lib/auth.ts` types accept; a typo is a type error only where the type is used.

## How to change it

1. Add or change a word on the landing page: edit the field in both `english` and `turkish` in `landing.ts`. To add a new field, add it to the `LandingContent` type and to both defaults, then render it in `app/page.tsx` (or a component). Admin edits will pick it up via `merge`; the admin editor `admin-panel.tsx` may need a form for it.
2. Add a new landing section: add the key to `LandingContent`, a `visible` flag, defaults in `english` and `turkish`, the id to `sectionOrder`, and render it in `app/page.tsx` guarded by `content.<section>.visible`. Put pictures or numbers in `site-data.ts`, not in the text.
3. Add a new module to the game menu: add a line to `gameModules` in `modules.ts` (id, label, path, group, deliveries, and `streams` or `httpOnly` if needed), add the matching page under `app/dashboard/games/[gameId]/<path>`, and make sure the id exists in the types of `lib/auth.ts` and in the backend. If it has new option lists (access levels, etc.), add an exported array here.
4. Change the legal text: edit both languages in `legal.ts`, bump `legalVersion` to today's date and change the same version in the backend. Use only the five placeholders `{name}`, `{address}`, `{email}`, `{country}`, `{site}`.
5. Add an engine page, a comparison or a guide: write `pages/content/<slug>.ts`, add it to the map in `pages/content.ts` and an entry to the list in `pages/index.ts`, and give it a world in `pages/worlds.ts` with its three files in `public/worlds/`. The build stops when the world is missing. The route, the sitemap, `llms.txt` and the links at the foot follow from the list.
6. Add a new sitemap part: add its name to `sitemapParts` in `sitemaps.ts`, then handle it in `app/sitemaps/[name]/route.ts` and list it in `app/sitemap.xml/route.ts`.
7. Change what a new script starts with: edit `pluginStarter`, `loopStarter` or `roomStarter` in `starter-code.ts`. Check the Luau API names against the server's Luau API first.
