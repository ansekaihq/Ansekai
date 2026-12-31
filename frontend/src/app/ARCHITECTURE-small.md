# Architecture: small route folders (compare, connect, engines, guides, llms.txt, privacy, refunds, share-image, sitemap.xml, sitemaps, terms)

Detailed per-symbol docs: [guide/en/frontend-app-small](../../../guide/en/frontend-app-small/README.md) ([part-1](../../../guide/en/frontend-app-small/part-1.md)). Turkish: [ARCHITECTURE-small.tr.md](ARCHITECTURE-small.tr.md).

## Parts and how they talk

```
 src/proxy.ts  --(pages set, site role, public flag)-->  route folders
   connect/page.tsx -> connect/consent-form.tsx (client) -> /api/oauth/approve | /api/oauth/deny
   pay/page.tsx -> pay/pay-form.tsx (client) -> backend GET /api/billing/link, then Paddle.js
   terms|privacy|refunds/page.tsx -> components/legal/legal-page (LegalPage, legalMetadata)
   engines|compare|guides/[slug]/page.tsx -> components/pages/article (Article, articleMetadata, articleSlugs) -> lib/pages
   llms.txt/route.ts -> getSite, siteOrigin, publicOffers, listed, monthlyPrice, landingContent, pages
   share-image/route.tsx -> fetchSite, landingContent, originOf, next/og ImageResponse
   sitemap.xml/route.ts, sitemaps/[name]/route.ts -> getSite, siteOrigin, listed, fetchShownJams, sitemapParts, xml, escape
```

Each folder is thin. Text, pictures and colors of the engine pages, comparisons and guides are in `lib/pages`, their look is in `components/pages`; text of legal pages in `lib/legal`, consent texts in `lib/i18n`, landing text in `lib/landing`. The plans come from the server with `/api/site`.

## Main data flows

Consent:
```
program -> backend /oauth/authorize -> browser /connect?request=<id>
  Consent(): error/no request -> Problem
             no user          -> redirect /login?next=/connect?request=<id>
             getOAuthRequest  -> null -> "expired" Problem
             else ConsentForm -> POST approve {request, scopes, games:"all"|[ids]} or deny {request}
                              -> response {redirect} -> window.location.assign(redirect)
```

Machine-readable:
```
crawler -> /sitemap.xml -> index of /sitemaps/pages.xml, /sitemaps/jams.xml (while the landing names a game jam), /sitemaps/legal.xml
        -> /sitemaps/<name>.xml -> urlset (pages: "/" + share-image, and the pages of lib/pages with lastmod and their pictures, on ansekai.dev only; jams: the page of each jam the landing names, without its code, with its picture; legal: 2 languages per path with hreflang)
model   -> /llms.txt -> site + its plans (price from Paddle offers if payments on, else of the plan) + legal links + the pages of lib/pages
chat app-> /share-image -> PNG 1200x630
```
`llms.txt`, `sitemap.xml` and `sitemaps/*` answer only when `listed(site)`; otherwise 404 (index: empty). `share-image` does not check `listed`.

## State and where it lives

No database or files are written by this module. State:
- Memory (browser): `ConsentForm` state (`scopes`, `every`, `games`, `pending`, `error`).
- Files read: `share-image` reads `fredoka-500.woff` and `fredoka-700.woff` once at module load into the `fonts` promise.
- Everything else is read per request from the backend (site, offers, OAuth request).

## Threads and locks

None in this module. It runs in the Next.js server (async) and in the browser. The `fonts` promise is shared by all requests.

## How it fails and recovers

- `publicOffers` returns null on any failure; prices fall back to those of the plans.
- `getOAuthRequest` returns null without cookie, with a malformed id, or on a non-ok answer; the page shows "expired".
- The form shows `words.failed` on any bad answer or network error and re-enables the controls.
- After a good approve/deny the form stays `pending` on purpose until the browser leaves.
- `share-image`: if the font files cannot be read (working directory differs), the load fails (unclear: exact error behavior is Next.js runtime).

## Security boundaries

- The proxy answers 404 when the server is not set up, is a node, or is not public.
- `/connect` is `robots: { index: false }`, needs a logged-in user, and passes the user's cookie to the backend.
- `/pay` is `robots: { index: false }` and needs nobody to be signed in: whoever got the link by mail pays there. It shows the account with the first letter of its email, or that the payment belongs to none, before a card is typed; the amount and the rest stand in the checkout of Paddle.
- `getOAuthRequest` checks the id shape (`/^[0-9a-f-]{36}$/`) before calling the backend.
- The form can only show scopes listed in `groups`; the real decision is by the backend (unclear: backend code is outside this module). Scopes in `changing` are labeled as able to change a game. The form warns that the app is not verified (`words.unverified`).
- The redirect after approve or deny comes from the backend response, which checked it; the form follows it only when its scheme leaves the page (`leavesThePage`: no `javascript:`, `data:` and similar).
- Sitemap URLs go through `escape()`. The sitemap part name is checked against `sitemapParts`.
- `llms.txt` holds no secrets.
- The pages below `engines`, `compare` and `guides` are the same for everybody and read nothing of a request (`ensureStatic = "navigation"` makes the build fail otherwise). Who may see them is decided in `src/proxy.ts` with every request.

## Performance limits

The pages of `lib/pages` are built once, a request only costs the question of the proxy whether the site is open. Cache-Control: these pages 60 s in shared caches (set in `next.config.ts`), `llms.txt`, `share-image` and the sitemaps (`xml()`) 60 s, so an edit of the admin shows within a minute. A 404 of `llms.txt` or a sitemap is `no-store`. The share image shows the first 4 engines only. Offers are fetched with `cache: "no-store"`.

## How it is tested

No test file in `Ansekai/frontend` covers these routes (searched for tests mentioning them; none found). (unclear: whether e2e tests elsewhere in the repo touch them.)

## How to add or change

1. New scope: add to a group in `groups` in `connect/consent-form.tsx` (and `changing` if it changes data); add text to `words.scopes` in `lib/i18n` in both languages.
2. New legal document: add to `legalPaths` and the text tables in `lib/legal.ts`; copy `terms/page.tsx` into a new folder; add the folder name to `pages` in `src/proxy.ts`; add its name to `legalNames` in `llms.txt/route.ts`.
3. New sitemap part: add to `sitemapParts` in `lib/sitemaps.ts` and add a branch in `sitemaps/[name]/route.ts` (otherwise it falls into the legal branch).
4. Change the share picture: edit the JSX in `GET` of `share-image/route.tsx`; words come from `lib/landing`.
5. Change the model text: edit `GET` in `llms.txt/route.ts`; the plans are the cards of the landing.
6. New engine page, comparison or guide: nothing here, see [lib](../lib/ARCHITECTURE.md). The folders make every page of their group from the list. A new group needs its name in `pageGroups`, a folder like these three and its name in the two cache rules of `next.config.ts`.
7. Any new route folder: add its first path part to the `pages` set in `src/proxy.ts`.
