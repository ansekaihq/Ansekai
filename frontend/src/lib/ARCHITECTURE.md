# frontend-lib: architecture

Module: `frontend/src/lib`, the toolbox of the Next.js website (not the `kumi/` subfolder, which is its own module). Details per function: `guide/en/frontend-lib/part-1.md` and `part-2.md`. Index: [guide/en/frontend-lib/README.md](../../../guide/en/frontend-lib/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: Ansekai = the game backend product. main = the central server that runs the site, the panel and the network. node = an extra server that holds games (it has no site). Tsunagi = the io_uring network engine. Kura = the object store. room = a short game session. plugin, loop, room template = Luau scripts of a game owner. Kumi = visual scripting. world = a saved physics scene. Paddle = the payment company. panel = the logged-in dashboard.

## Parts and how they talk

The module has no running parts of its own. It is a set of files that pages import. They group like this.

```
                      pages (app/*)  and  components/*
                               |
   +---------------+-----------+------------+------------------+
   |               |                        |                  |
 BACKEND ASKERS   TEXT AND DATA          FORMATTERS        BROWSER TOOLS
 auth.ts          i18n.ts                billing.ts        paddle.ts
 site-fetch.ts    landing.ts             format.ts         ping.ts
 site.ts          legal.ts               initials.ts       use-regions.ts
 listing.ts       modules.ts             metrics.ts        world-file.ts
                  countries.ts           known-apps.ts     return-to.ts
                  site-data.ts                             markdown.ts
                  starter-code.ts                          sitemaps.ts (server, XML)
```

Imports between files of the module:

```
site.ts ---> site-fetch.ts ---> i18n.ts (isLanguage), legal.ts (type Legal)
auth.ts ---> site-fetch.ts (backendUrl, backendHeaders), billing.ts (type Billing), site-data.ts (type PlanId)
listing.ts -> site-fetch.ts (backendUrl, backendHeaders), landing.ts (landingContent), site-data.ts (plans), billing.ts (types)
landing.ts -> i18n.ts (type Language)
billing.ts -> site-data.ts (plans price strings, type PlanId)
modules.ts -> auth.ts (module setting types)
```

`site-fetch.ts` is kept apart from `site.ts` on purpose: `proxy.ts` runs before any page and cannot read page headers, and `site.ts` imports `server-only`.

## Main data flows

### 1. A panel page asks the backend

```
browser --cookie--> server.mjs  (adds x-ansekai-client = visitor address, x-ansekai-frontend = secret)
                       |
                       v
                  Next server page (server component)
                       |  getCurrentUser() / getGames() / getGame(id) / getBilling() ...   [auth.ts]
                       |      backendRequest(): cookie of this request + backendHeaders(client)
                       v
                  fetch ${backendUrl}/api/...   cache: "no-store"
                       |
                       v
                  JSON -> typed value  -> props -> client components
                                                   priceText() dayText() bytes() timeAgo() initials() knownApp()
```

### 2. A visitor opens the home page

```
getSite() [site.ts] -> fetchSite(client) [site-fetch.ts] -> GET /api/site
      backend down or not OK  -> fallbackSite (closed site)
      ok                      -> {...fallbackSite, ...json}, language checked by isLanguage
publicOffers(client) [listing.ts] -> GET /api/billing/offers   (null on any failure)
landingContent(language, site.content) [landing.ts] = merge(defaults, saved edits)
monthlyPrice(plan, offers) -> offer price, else plans[] of site-data.ts
listed(site) -> public && landing && seo.visible  (robots, sitemap, llms.txt)
```

### 3. Admin edits the landing text

```
admin panel form -> changedFrom(default, edited) -> only the differences are sent and saved by the backend
page render      -> merge(default, saved)        -> full LandingContent
```

### 4. Paying

```
checkout-form.tsx / balance-view.tsx
   loadPaddle(env, token)  -> <script> from cdn.paddle.com (once)  -> Paddle.Initialize({eventCallback})
   onPaddleEvent(listener) -> hears checkout.loaded / checkout.updated (totals)
   Paddle.Checkout.open(...)   the card goes to Paddle, never to this site
```

### 5. Regions and ping (browser)

```
useRegions(): GET /api/site/regions  -> list (names first)
              for each region: 5 x GET {probe}/api/network/ping, drop first, median = ping
              sort by ping, null last   (cached in module variables until reload)
```

## State and where it lives

| State | Where | Lifetime |
|---|---|---|
| Users, games, billing, landing edits, legal acceptances | Backend database (not here) | Permanent, owned by the backend |
| Default texts, plans, option lists | Source code (`i18n.ts`, `landing.ts`, `legal.ts`, `site-data.ts`, `modules.ts`) | Until the next deploy |
| `legalVersion` | Source code, also kept by the backend | Until legal text changes |
| Paddle object and listeners | Module variables `loading`, `listeners` in `paddle.ts` (browser memory) | One page load |
| Regions and pings | Module variables `regions`, `listed` in `use-regions.ts` (browser memory) | One page load; a failed list is cached as `[]` |
| Return address after sign in | `sessionStorage` key `ansekai-return` | One tab; removed when read by `takeReturn` |
| Environment | `ANSEKAI_BACKEND_URL` (default `http://127.0.0.1:4000`), `ANSEKAI_FRONTEND_SECRET` | Process start |

The module writes no files and no database rows. Every backend call uses `cache: "no-store"`.

## Threads and locks

None. Server files run inside Next's request handling and keep no shared mutable state. The only shared state is in the browser: `loading` and `listeners` (`paddle.ts`), `regions` and `listed` (`use-regions.ts`). They are cached promises, and JavaScript is single-threaded, so no lock is needed. `use-regions.ts` uses a `gone` flag so a finished request does not set state after the component is removed.

## How it fails and recovers

| Situation | What happens |
|---|---|
| Backend unreachable for `fetchSite` | `fallbackSite`: closed site (`setup: true`, not public). Never opens a private site. |
| `adminState`, `adminNetwork` fail | Return `null`; the page treats it as a missing page. |
| `getCurrentUser` fails | `null` (looks logged out). |
| `getBilling` fails | `{ enabled: false }` (looks like payments are paused). |
| `getPlanRequest` fails | `{ open: false, request: null }`. |
| `getGames`, `getGame` not OK | Throw (Next error page). `getGame` 404/401 gives `null`; 503 redirects to `/dashboard/games/<id>/down`. |
| `getRegions`, `getOAuthRequest` | Non-OK gives an empty value or `null`; a network error throws. |
| `publicOffers` fails | `null`; prices fall back to `plans` in `site-data.ts`. |
| Paddle script fails | `loadPaddle` rejects and resets `loading` so a retry works. If the script loads but `window.Paddle` is missing, `loading` is not reset. |
| Ping fails | `timePing` and `measure` give `null`. |
| `takeReturn` with blocked storage | `null`. |
| `readWorld` on a bad file | Throws `not the file of a world` or a JSON error. |

Recovery is by reloading the page; nothing is retried in the background.

## Security boundaries

What it trusts:
- The backend's JSON (types are cast, not validated at run time).
- The header `x-ansekai-client`, put there by `server.mjs`. The backend only believes it together with the secret.
- The world file: the server already checked every number, so `readWorld` does not validate deeply.

What it checks:
- `backendHeaders` sends nothing when there is no visitor, so a request without `server.mjs` is a stranger to the backend.
- `getOAuthRequest` sends only ids that match `/^[0-9a-f-]{36}$/`.
- `safeReturn` allows only `^/connect\?request=[0-9a-f-]{36}$`.
- `markdown.ts` escapes raw HTML and uses `safeSrc` and `safeHref` allow-lists.
- `fetchSite` accepts only `"en"` or `"tr"` as language.
- Paddle.js loads only from `https://cdn.paddle.com/paddle/v2/paddle.js`; the card never reaches Ansekai.
- `countryCodes` leaves out Cuba, Iran, North Korea and Syria.
- `server-only` imports stop `auth.ts` and `site.ts` from entering a client bundle.
- Weak spot: `pluginStarter` puts the name straight into Luau text (unclear: the caller may validate it).

## Performance limits

- Every fetcher is a fresh HTTP call (`no-store`); a page that calls several of them makes several calls in a row or parallel, as the page decides.
- `useRegions` makes up to 5 requests per region, in parallel across regions, once per page load.
- `readWorld` copies binary parts with `slice`, which briefly doubles memory for big meshes.
- `i18n.ts` (about 1700 lines) and `landing.ts` are large.
- `monthsInYear` is 10: a year is priced as ten months.

## How it is tested

No test file covers the files of this module directly (unclear: none found for them). The only tests in `frontend/src/lib` are for the `kumi/` subfolder, run by `npm test` (`node --test src/lib/kumi/*.test.ts`): `kumi/compile.test.ts`, `kumi/import.test.ts`, `kumi/layout.test.ts`. They belong to the frontend-kumi module. Safety nets here are the type checker (the `Dictionary` type forces both languages to have the same keys) and the build.

## How to add / change

1. **New panel text.** Add the key to `english` in `i18n.ts`, then to `turkish` (the compiler complains if you forget). Read it as `dictionaries[language].<section>.<key>`.
2. **New language.** Extend `Language`, `languages`, `isLanguage`, add a full `Dictionary` and register it in `dictionaries`. Check `site-fetch.ts`, `components/site/use-language.ts`, and the setup form. Also add copies in `landing.ts` and `legal.ts`.
3. **New backend fetcher.** In `auth.ts` add an async function using `backendUrl`, `await backendRequest()` and `cache: "no-store"`. Decide failure behavior (null, default, or throw) and write the answer type next to it.
4. **New billing helper.** Put the type in `billing.ts` (inside the `enabled: true` branch of `Billing` if it exists only when payments are on). Keep functions pure and use `money()` for currency text.
5. **Landing text.** Edit the field in both `english` and `turkish` of `landing.ts`. A new field: add it to `LandingContent` and both defaults. A new section: also a `visible` flag, `sectionOrder`, and render it in `app/page.tsx`. `merge` only walks keys of the default.
6. **Legal text.** Edit both languages in `legal.ts`, bump `legalVersion` and the same version in the backend. Use only the placeholders `{name}`, `{address}`, `{email}`, `{country}`, `{site}`.
7. **New game module in the menu.** Add a line to `gameModules` in `modules.ts`, add the page under `app/dashboard/games/[gameId]/`, and make sure the id exists in the types of `auth.ts` and in the backend.
8. **New known AI app.** Add `{ name, match, color, svg }` to `apps` in `known-apps.ts`, before any entry whose regex could also match it.
9. **New buyer country.** Add the ISO code to `countryCodes` in alphabetical order.
10. **New sitemap part.** Add the name to `sitemapParts`, handle it in `app/sitemaps/[name]/route.ts`, list it in `app/sitemap.xml/route.ts`.
11. **New starter script.** Edit `pluginStarter`, `loopStarter` or `roomStarter` in `starter-code.ts` and check the Luau API names first.
12. **Plan price change.** Change it in `landing.ts` (both languages), `site-data.ts` (`plans`, `planStats`), `legal.ts` if named, and the backend. Nothing updates the others.
