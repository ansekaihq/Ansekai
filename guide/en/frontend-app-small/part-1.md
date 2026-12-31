# frontend-app-small — part 1: connect, engines, compare, guides, llms.txt, privacy, refunds, share-image, sitemap.xml, sitemaps, terms

## What this part is

Ansekai is a backend for multiplayer games (accounts, saves, realtime database, rooms, plugins, and a web panel). The web panel and landing site are a Next.js app in `Ansekai/frontend`. In Next.js, every folder under `src/app` is a URL. A `page.tsx` file draws an HTML page. A `route.ts` or `route.tsx` file answers an HTTP request with any content (text, XML, a picture).

This part covers the small route folders of that app: `/connect` (the page where a user allows an outside program, for example Claude Code over MCP, to use their Ansekai account, which is an OAuth consent page), `/engines/<slug>`, `/compare/<slug>` and `/guides/<slug>` (the pages people find with a search), `/llms.txt` (a plain text summary for AI models), `/terms`, `/privacy` and `/refunds` (the three legal pages), `/share-image` (the 1200x630 picture shown when the site link is pasted in Discord, X and so on), and `/sitemap.xml` with `/sitemaps/<name>.xml` (the sitemap for search engines). Each folder is one section below.

None of these files holds big logic. They are thin: they read the site settings (`getSite`, `fetchSite`, `siteOrigin`), use helper libraries in `src/lib` and `src/components`, and return the result. The text of the engine pages, comparisons and guides, of the legal pages and of the consent page lives elsewhere (`lib/pages`, `lib/legal`, `lib/i18n`); this part only wires it up.

## How it works from start to finish

Before any of these routes runs, `src/proxy.ts` (the Next.js proxy, a gate that runs before every request) asks the backend about the site. It has a set called `pages` which includes `connect`, `share-image`, `sitemap.xml`, `sitemaps`, `llms.txt`, `terms`, `privacy`, `refunds`. These are the first path parts that count as real pages. `engines`, `compare` and `guides` have a check of their own there: a path of the list passes, any other is a 404. If the server is not set up, or is a node (a machine that only runs games), or is not public, the proxy shows a 404 and the routes below never run.

```
/connect?request=<id>
   page.tsx -> Consent()
      no request / error  -> Problem card
      not logged in       -> redirect /login?next=/connect?request=...
      getOAuthRequest(id) -> null -> "expired" Problem card
      else                -> ConsentForm (client side)
            Allow -> POST /api/oauth/approve {request, scopes, games}
            Deny  -> POST /api/oauth/deny    {request}
            answer {redirect} -> browser goes to the program's own address

/engines/* /compare/* /guides/* -> finished HTML from the build, the proxy only asks whether the site and its landing are open
/terms /privacy /refunds  -> LegalPage(document, ?lang=)
/llms.txt                 -> text built from site + plans + offers
/share-image              -> ImageResponse PNG
/sitemap.xml              -> index listing /sitemaps/pages.xml, /sitemaps/jams.xml (while there is a jam) and /sitemaps/legal.xml
/sitemaps/pages.xml|jams.xml|legal.xml -> urlset
```

The three public machine-readable routes (`llms.txt`, `sitemap.xml`, `sitemaps/*`) share one rule: they answer only when `listed(site)` is true, that is, the site is public, has a landing page, and the landing SEO setting is visible. Otherwise they answer 404 (or an empty index).

## Files

### `Ansekai/frontend/src/app/connect/consent-form.tsx` — the client-side consent form

A React client component (`"use client"` at the top, so it runs in the browser). It shows who is asking (the app name and logo), the permissions ("scopes") it asked for, as switches grouped by topic, a choice of all games or some games, a warning, and Allow / Deny buttons. It imports styles from `connect.module.css` (the CSS module of this page: it styles the card, the bridge picture, chips, switches, segments and buttons). A "scope" is one permission string like `games:read`.

Other imports: `AppMark` from `components/ui/app-mark` draws the asking app's logo tile (`name`, `logo`), `OAuthRequest` is a type from `lib/auth`, and `ReactNode` types the SVG `icon` of each group.

#### `Words` (type)
Alias for `Dictionary["connect"]`, the translated texts of the connect page from `lib/i18n`. Used for the `words` prop.

#### `groups` (constant)
List of scope groups, in the order the user reads them. Each has an `id` (`games`, `code`, `data`, `players`, `insights`), an SVG `icon` path, and the scopes inside: `games:read`, `games:write`; `code:read`, `code:write`, `code:publish`, `code:delete`; `data:read`, `data:write`; `players:read`, `players:write`; `metrics:read`, `logs:read`. The group title comes from `words.groups[id]`. A scope not in this list can never be shown, even if the program asked for it (the form filters by this list).

#### `changing` (constant)
A `Set` of scopes that can change a live game or its players: `games:write`, `code:publish`, `code:delete`, `data:write`, `players:write`. Rows with these scopes get an extra label (`words.changes`).

#### `splitName(name)`
Private helper. Splits a client name like `Claude Code (ansekai-dev)` with a regex into `main` ("Claude Code") and `tag` ("ansekai-dev", the name the user gave it here). Without parentheses, returns the whole name as `main` and an empty `tag`. Called once in `ConsentForm`.

#### `leavesThePage(address)`
Private helper. True when the address is a valid URL whose scheme takes the browser somewhere else: `javascript:`, `data:`, `vbscript:`, `blob:`, `file:` and `about:` are refused, the browser would run or show those in this page. The server checked the address already. Called in `decide`.

#### `ConsentForm({ request, detail, words })` (exported component)
Parameters: `request` is the id string of the waiting OAuth request, `detail` is an `OAuthRequest` from `lib/auth` (client name/logo/redirect host, asked scopes, the user's games, the previous grant, the user), `words` the texts. Returns the card.

State:
- `scopes`: starts as the asked scopes that also appear in `detail.previous.scopes` (what the user gave last time); if that is empty or there is no previous grant, all asked scopes start on.
- `every` (true = all games): starts true unless the previous grant had a `games` list.
- `games`: ids of the chosen games, starts from the previous grant or empty.
- `pending`: a request is in flight (disables all controls).
- `error`: message to show.

`asked` is `groups` filtered to the scopes the program really asked for (`detail.scopes`), empty groups dropped.

Inner `toggle(list, item)`: returns the list without the item if it is in, with it if not. Used by the switches and game chips.

Inner `decide(allow)`: 
- On allow with no scope picked, sets `words.pickScope` and stops. On allow with "some games" chosen but none picked, sets `words.pickGame` and stops.
- Sets `pending`, clears the error, then POSTs JSON to `/api/oauth/approve` with `{ request, scopes, games: every ? "all" : games }`, or to `/api/oauth/deny` with `{ request }`.
- If the response is ok and has a `redirect` that `leavesThePage` accepts, it does `window.location.assign(redirect)`. The program gets its code (or its refusal) on its own address, which may be an app on the user's machine. The page never leaves `pending` in that case.
- Any other result (bad status, no `redirect` or one that isn't accepted, network error, caught by an empty `catch`) shows `words.failed` and sets `pending` false.
The two API endpoints are in the backend/Next API layer, not in this part (unclear: their code is outside this chunk).

The render: a "bridge" picture (app mark, a lock on a wire, the Ansekai mark), a title where `{app}` in `words.title` is replaced by the bold app name, chips (the tag and "returns to host", `words.returns` with `{host}` replaced by `detail.client.redirectHost`), a lead text, the signed-in account (first letter of name or email), the scope groups with `role="switch"` checkboxes, the games section (if the user has no games it shows `words.noGames`; otherwise a two-button radio group and, for "some", a chip per game), the `words.unverified` warning (the app is not verified), the error line, and the two buttons. Edge case: the avatar uses `detail.user.name || detail.user.email`.

### `Ansekai/frontend/src/app/pay/` — the page of a payment link

`https://<site>/pay` is the default payment link at Paddle, which puts `?_ptxn=<transaction>` behind it in its mails. Nobody signs in here.

#### `PayPage`, `Payment` (`page.tsx`)
Server components. Read the transaction from `_ptxn` or `payment` and the language from `lang` (else the one of the site), ask the backend with `getPaymentLink`, and give both to `PayForm`. `robots` keeps search engines out.

#### `PayForm({ id, link, words, names, language, email })` (`pay-form.tsx`)
Client component. A link that isn't `open` shows a title and a sentence for its state and loads nothing of Paddle. An open one says first whose payment it is: yours, the account with the first letter of its email, or none of this site, with the address of who sells for questions. Then it renames `_ptxn` in the address to `payment`, so loading the page again still works and Paddle.js doesn't open it by itself, and opens the transaction in the element `paddle-payment` (`inlineCheckout`). `checkout.completed` shows the thanks, `checkout.error` that Paddle can't open it, with a button to try again. In the sandbox a line says that no money moves.

### `Ansekai/frontend/src/app/connect/page.tsx` — the /connect server page

Server component. Sets `metadata` (title "Connect an app · Ansekai", `robots: { index: false }` so search engines skip it).

#### `metadata` (constant)
Title and noindex.

#### `Consent({ searchParams })` (private async component)
Picks the dictionary by `(await getSite()).language` and takes `.connect`. Reads `request` and `error` from the query. Rules in order:
1. `error` present or no `request`: shows `Problem` with `errorTitle`/`errorText`.
2. No current user (`getCurrentUser()`): `redirect` to `/login?next=` plus the encoded `/connect?request=<request>`, so after login the user comes back.
3. `getOAuthRequest(request)` (calls the backend `/api/oauth/request?id=` with the user's cookie; returns null if no cookie, if the id is not a 36 char hex-and-dash id, or on a non-ok answer): null shows the "expired" problem card.
4. Otherwise renders `ConsentForm`.
The caller is a program that sent its user here from the backend `/oauth/authorize` (the general OAuth 2.1 server; the remote MCP server at `/mcp` is its first client).

#### `Problem({ title, text, home })` (private component)
A card with a title, a text and a link to `/dashboard` (label `home`).

#### `ConnectPage({ searchParams })` (default export)
Page shell: header with `Logo`, a `main`, and `Suspense` (fallback an empty card) around `Consent`. Suspense is needed because `Consent` reads request data (cookies, query) asynchronously.

### `Ansekai/frontend/src/app/{engines,compare,guides}/[slug]/page.tsx`: engine pages, comparisons and guides

Three files that differ only in the name of their group. Together they make 19 pages: 3 engines, 7 comparisons, 9 guides. What the pages say and which place each one has is in `lib/pages`, how they look in `components/pages/article.tsx`.

#### `ensureStatic` (constant)
`"navigation"`: Next builds the whole page into plain HTML and stops the build when anything on it asks for a header, a cookie or the backend. So a visitor gets a finished file, and a crawler the whole text and the title in the `<head>` without scripts.

#### `instant` (constant)
`false`: a click waits for the finished page. The other way Next offers is a `Suspense` with a placeholder, and that would put the text behind a script.

#### `generateStaticParams()`, `generateMetadata({ params })`, `Page({ params })`
Hand the group and the slug to `articleSlugs`, `articleMetadata` and `Article`. An unknown slug ends in `notFound()`, the proxy already answers it with a 404 before. There is no page at `/engines`, `/compare` or `/guides` alone.

### `Ansekai/frontend/src/app/llms.txt/route.ts` — text for language models

Follows the llmstxt.org idea: one plain text file where an AI reads first what the site is.

#### `legalNames` (constant)
Typed `as const`, keyed `terms`, `privacy`, `refunds`. English names for the three legal documents: Terms of Service, Privacy Policy, Refund Policy.

#### `GET()`
Gets site, origin and public offers in parallel (`getSite`, `siteOrigin`, `publicOffers(header x-ansekai-client)`; the offers call asks the backend `/api/billing/offers` and returns null on any failure). If `!listed(site)` returns 404 "Not found" text. Otherwise builds lines:
- `# Ansekai`, a quote line with the English SEO description (`landingContent("en", site.content).seo.description`), a paragraph on what Ansekai is, and a paragraph explaining that Content (texts and remote config) answers only over HTTP with ETag and 304, holds no secrets and is read with the game key.
- If `site.docsUrl` is set (trailing slashes removed): a "Documentation" list with `/llms.txt`, `/llms-full.txt` and the root of the docs site.
- "Plans": one line per card of the landing (`cardsOf(pricing, plansOnShow(site, offers), "en")`) with the price from `monthlyPrice(card, offers)` ("free" for the free plan, else amount plus currency a month) and the perks. Prices are Paddle prices when payments are enabled, else those of the plans. Then a link to the prices. Without a plan the whole part stays away.
- A "Site" list: landing, sign in, and one line per `legalPaths` entry.
- "Engines", "Comparisons" and "Guides": a line with the description for each page of `lib/pages`, always with the address of ansekai.dev, where the original is.
Response: `text/plain; charset=utf-8`, `Cache-Control: public, max-age=60`. The text is always English.

### `Ansekai/frontend/src/app/privacy/page.tsx` — the privacy page
### `Ansekai/frontend/src/app/refunds/page.tsx` — the refund policy page
### `Ansekai/frontend/src/app/terms/page.tsx` — the terms of service page

The three files are identical except for the document name (`"privacy"`, `"refunds"`, `"terms"`). Each has the same three pieces.

#### `generateMetadata({ searchParams })`
Next.js calls it to make the `<head>`. Reads `lang` from the query and returns `legalMetadata(<document>, lang)` from `components/legal/legal-page`. That helper picks the language (`en` or `tr` if asked, else the site language), and makes title, description, canonical link, `hreflang` alternates and OpenGraph data.

#### `Page({ searchParams })` (default export)
Wraps `Document` in `Suspense` (fallback null) because the query is read asynchronously.

#### `Document({ searchParams })` (private)
Awaits `lang` and renders `<LegalPage document="..." asked={lang} />`. `LegalPage` returns a 404 when the site role is `node`, picks the language, takes the text from `legalText(...)` with the site's `legal` settings and the host, and shows the date from `legalVersion`.

### `Ansekai/frontend/src/app/share-image/route.tsx` — the link preview picture

Linked from `app/page.tsx` (OpenGraph image) and from the `pages` sitemap part.

#### `fonts` (constant)
A promise that reads `src/app/fonts/fredoka-500.woff` and `fredoka-700.woff` once at module load (relative to `process.cwd()`); every request reuses it.

#### `GET(request)`
Loads the site with `fetchSite(header x-ansekai-client)`, gets the landing content for the site language, the host from `originOf(request.headers)`, the first sentence of the SEO description (split on a period followed by whitespace), and the first four `engines.items`. Returns an `ImageResponse` (from `next/og`, it turns JSX into a PNG) of 1200x630: Ansekai logo and host on top, the hero title large, the sentence, and four engine boxes at the bottom; the name is dark when the engine `status` is `ready`, grey otherwise, and the state text is green for ready. Colors are fixed hex values. Header: `Cache-Control: public, max-age=60`. Only words, no photos. Note: unlike the sitemap routes, it does not check `listed(site)`.

### `Ansekai/frontend/src/app/sitemap.xml/route.ts` — the sitemap index

#### `GET()`
Gets site and origin. If `listed(site)` it makes one `<sitemap><loc>` per entry of `sitemapParts` (`pages`, `jams`, `legal`; `jams` only while the landing names a jam) pointing to `<origin>/sitemaps/<part>.xml`; otherwise the index is empty. Returns through `xml()`. The docs site has its own sitemap and its own `robots.txt` names it.

### `Ansekai/frontend/src/app/sitemaps/[name]/route.ts` — one part of the sitemap

The `[name]` folder is a dynamic segment: `/sitemaps/pages.xml` gives `name = "pages.xml"`.

#### `GET(request, { params })`
Strips `.xml` from the name. If it is not in `sitemapParts` or the site is not `listed`, answers 404 text. Part `pages`: one URL, the landing `/`, `weekly`, priority 1.0, with an `image:image` pointing to `/share-image`, and behind it every page of `lib/pages` with `<lastmod>` and an `image:image` for each of its pictures (`worldOf`: the wide one and the closer ones), but only when the origin is `siteAddress` (`https://ansekai.dev`): on another server these pages are copies whose canonical leads there. Part `jams`: the game jams the landing names (`fetchShownJams`), each at `/jam/<name>` without its code, `daily`, priority 0.8, with its picture; without one it answers 404. A jam comes in by itself when the admin puts it on the landing and leaves with its end. Part `legal`: for each path in `legalPaths` two URLs, the site language at the plain address and the other language at `?lang=<other>`; each carries `xhtml:link` alternates for both languages plus `x-default` (the plain address); `yearly`, priority 0.3. All URLs go through `escape()`.

### Helpers used (not in this chunk, for reference)
`src/lib/sitemaps.ts` holds `xml(body)` (adds the XML header, `application/xml`, `max-age=60`), `escape(text)` (turns `& < > "` into entities) and `sitemapParts`. `src/lib/listing.ts` holds `listed`, `publicOffers`, `monthlyPrice`, `plansOnShow`, and `src/lib/plan-cards.ts` holds `cardsOf`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `groups` | 5 groups, 12 scopes | Scopes the consent form can show |
| `changing` | 5 scopes | Scopes marked as able to change a game |
| llms.txt cache | `max-age=60` | 1 minute |
| share-image cache | `max-age=60` | 1 minute |
| sitemap cache (`xml`) | `max-age=60` | 1 minute |
| share image size | 1200 x 630 | Size Discord, X expect |
| engines on the picture | first 4 | `slice(0, 4)` |
| `sitemapParts` | `pages`, `jams`, `legal` | Sitemap parts |
| legal changefreq / priority | yearly / 0.3 | In sitemap |
| landing changefreq / priority | weekly / 1.0 | In sitemap |
| request id check | `/^[0-9a-f-]{36}$/` | In `getOAuthRequest` |

## Things that bite

- The proxy `pages` set in `src/proxy.ts` must contain the first path part of every new route here, or it is treated as an admin page.
- `/connect` needs a cookie: `getOAuthRequest` returns null without one, which looks like "expired".
- The form sends `games: "all"` or a list of ids; the backend must understand both (unclear: backend code is outside this chunk).
- After a successful approve/deny the form intentionally stays in `pending` until the browser leaves.
- The `.xml` suffix is cut from the name with a cast, and the check against `sitemapParts` is what keeps other names out.
- `share-image` reads font files from `process.cwd()`; if the app runs from another folder the read fails at load.
- `llms.txt` is English only on purpose; the legal pages and the consent page are translated.
- Adding a part to `sitemapParts` without handling it in `sitemaps/[name]/route.ts` makes it fall into the legal branch.

## How to change it

1. To add a new scope to the consent page: add it to a group in `groups` in `consent-form.tsx` (and to `changing` if it can change data), then add its text to `words.scopes` in `lib/i18n` for both languages.
2. To add a new legal document: add it to `legalPaths` and the text tables in `lib/legal.ts`, create a folder with a `page.tsx` copying `terms/page.tsx`, add the folder name to `pages` in `src/proxy.ts`. The sitemap and `llms.txt` pick it up from `legalPaths` (add its name in `legalNames` in `llms.txt/route.ts`).
3. To add a new sitemap part: add the name to `sitemapParts` in `lib/sitemaps.ts` and a branch in `GET` of `sitemaps/[name]/route.ts`.
4. To change the share picture: edit the JSX in `GET` of `share-image/route.tsx`; for the words, change the landing content in `lib/landing`.
5. To add an engine page, a comparison or a guide: nothing here, the folders make every page of their group from the list in `lib/pages`. See the guide of `lib`, part 2.
6. To change what models read about plans: edit the text lines in `GET` of `llms.txt/route.ts`; the plans come from the server, `/api/site`.
