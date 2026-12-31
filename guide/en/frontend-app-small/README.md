# frontend-app-small: the small route folders of the web app

## What it is, in plain words

Ansekai is a backend for multiplayer games (accounts, saves, realtime database, rooms, plugins) with a web panel. The panel and the landing site are one Next.js app in `Ansekai/frontend`. In Next.js, each folder under `src/app` is a URL. A `page.tsx` draws an HTML page. A `route.ts` / `route.tsx` answers an HTTP request with any content (text, XML, a picture).

This module is eleven small folders of that app. Each is thin: it reads the site settings, or a list in `lib`, and returns a result.

- `connect`: the OAuth consent page. An outside program (for example Claude Code through the remote MCP server) sends its user here to ask "may this app use your Ansekai account?".
- `engines/[slug]`, `compare/[slug]`, `guides/[slug]`: the pages people find with a search, like "Multiplayer backend for Godot" or a comparison with Nakama.
- `llms.txt`: a plain text summary of the site for AI models.
- `terms`, `privacy`, `refunds`: the three legal pages.
- `share-image`: the 1200x630 picture shown when a site link is pasted in Discord, X and so on.
- `sitemap.xml` and `sitemaps/[name]`: the sitemap for search engines.

## Where it sits in the system

```
browser / search engine / AI model / outside program
        |
   src/proxy.ts   (gate: 404 if not set up, node, or not public; "pages" set lists allowed first path parts)
        |
   these route folders
        |
   getSite / fetchSite / siteOrigin / publicOffers / getOAuthRequest   (src/lib)
        |
   backend HTTP API (/api/billing/offers, /api/oauth/request, /api/oauth/approve, /api/oauth/deny)
```

Who calls them: browsers, crawlers and the backend `/oauth/authorize` redirect (for `/connect`). What they call: helpers in `src/lib` and `src/components`, and from the consent form the two OAuth API endpoints (their code is outside this module).

## Files

| File | What it holds | Where to read |
|---|---|---|
| `connect/consent-form.tsx` | Client form: scope switches, games choice, Allow / Deny | [part-1](part-1.md#ansekaifrontendsrcappconnectconsent-formtsx--the-client-side-consent-form) |
| `connect/page.tsx` | Server page: checks request, login, expiry | [part-1](part-1.md#ansekaifrontendsrcappconnectpagetsx--the-connect-server-page) |
| `jam/[slug]/page.tsx` | The page of a game jam | [frontend-jams](../frontend-jams/part-1.md#the-page-of-a-jam) |
| `engines`, `compare`, `guides`: `[slug]/page.tsx` | The three routes of the engine pages, comparisons and guides | [part-1](part-1.md#ansekaifrontendsrcappenginescompareguidesslugpagetsx-engine-pages-comparisons-and-guides) |
| `pay/page.tsx`, `pay/pay-form.tsx` | The page of a payment link of Paddle, for whoever got it by mail | [part-1](part-1.md#ansekaifrontendsrcapppay--the-page-of-a-payment-link) |
| `llms.txt/route.ts` | Text for language models: plans, prices, links | [part-1](part-1.md#ansekaifrontendsrcappllmstxtroutets--text-for-language-models) |
| `privacy/page.tsx` | Privacy page | [part-1](part-1.md#ansekaifrontendsrcappprivacypagetsx--the-privacy-page) |
| `refunds/page.tsx` | Refund policy page | [part-1](part-1.md#ansekaifrontendsrcapprefundspagetsx--the-refund-policy-page) |
| `terms/page.tsx` | Terms of service page | [part-1](part-1.md#ansekaifrontendsrcapptermspagetsx--the-terms-of-service-page) |
| `share-image/route.tsx` | Link preview PNG | [part-1](part-1.md#ansekaifrontendsrcappshare-imageroutetsx--the-link-preview-picture) |
| `sitemap.xml/route.ts` | Sitemap index | [part-1](part-1.md#ansekaifrontendsrcappsitemapxmlroutets--the-sitemap-index) |
| `sitemaps/[name]/route.ts` | `pages`, `jams` and `legal` sitemap parts | [part-1](part-1.md#ansekaifrontendsrcappsitemapsnameroutets--one-part-of-the-sitemap) |

Other sections of [part-1](part-1.md): [overview](part-1.md#what-this-part-is), [flow](part-1.md#how-it-works-from-start-to-finish), [constants and limits](part-1.md#settings-constants-and-limits), [pitfalls](part-1.md#things-that-bite), [how to change](part-1.md#how-to-change-it).

Architecture of the whole module: [ARCHITECTURE-small.md](../../../frontend/src/app/ARCHITECTURE-small.md). Turkish: [README](../../tr/frontend-app-small/README.md).

## Key concepts

- **Route folder**: a folder under `src/app` that becomes a URL.
- **Proxy** (`src/proxy.ts`): runs before every request. Its `pages` set must contain the first path part of every route here. The engine pages, comparisons and guides are checked against the list of `lib/pages` instead.
- **Built page**: the engine pages, comparisons and guides are made once, in the build, and are the same for everybody.
- **`listed(site)`**: true when the site is public, has a landing page and the landing SEO setting is visible. `llms.txt`, `sitemap.xml` and `sitemaps/*` answer only then.
- **Scope**: one permission string like `games:read`. The consent form shows scopes in groups.
- **Suspense**: wraps async server components that read the query or cookies.
- **`ImageResponse`** (`next/og`): turns JSX into a PNG.

## Reading order for a newcomer

1. [What this part is](part-1.md#what-this-part-is) and [the flow](part-1.md#how-it-works-from-start-to-finish).
2. The three legal pages (the simplest files), then `sitemap.xml` and `sitemaps/[name]`.
3. `llms.txt`, `share-image` and the three folders of the engine pages, comparisons and guides.
4. `connect/page.tsx`, then `connect/consent-form.tsx` (the biggest file).
5. [Pitfalls](part-1.md#things-that-bite) and [how to change](part-1.md#how-to-change-it).
6. Then [ARCHITECTURE-small.md](../../../frontend/src/app/ARCHITECTURE-small.md).
