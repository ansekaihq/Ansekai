# Frontend root: architecture

Scope: `server.mjs`, `src/proxy.ts`, `next.config.ts`, `package.json` in `Ansekai/frontend`. Details per symbol: [guide/en/frontend-root/part-1.md](../guide/en/frontend-root/part-1.md). Index: [README](../guide/en/frontend-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `server.mjs`: node `http` server that hosts Next. Stamps headers.
- Next request handler: applies `headers()` and `rewrites()` from `next.config.ts`.
- `src/proxy.ts`: gate before pages. Uses `fetchSite`, `fetchJam` and `adminState` from `src/lib/site-fetch.ts`, the list of `src/lib/pages/index.ts` and `listed` from `src/lib/listing.ts`.
- The C++ backend (port 4000, or `ANSEKAI_BACKEND_URL`): the only thing the panel calls.

## Main data flow

```
browser/Caddy
   |
server.mjs  name(): x-ansekai-client = clientOf(request), x-ansekai-frontend = ANSEKAI_FRONTEND_SECRET
   |
Next handler -- beforeFiles: /oauth/*, /mcp, /mcp/docs, /.well-known/oauth-* ----> backend
   |
proxy.ts (skipped by matcher for api/, oauth/, mcp, mcp/docs, _next/, files of characters/, models/, landing/, worlds/, draco/, logo/icon)
   |-- fetchSite() ---> GET /api/site
   |     not set up: non-local -> 404 rewrite; local -> /setup
   |     role node -> 404
   |     /setup when set up -> redirect /
   |     not public and not local -> 404
   |     "/" without landing -> redirect /login
   |     /engines/*, /compare/*, /guides/*: known page and landing on -> pass, next.config.ts sets Cache-Control for shared caches
   |       (+ X-Robots-Tag noindex when not listed, no-store when not public), else 404
   |-- /jam/<name> -> fetchJam() ---> GET /api/jam
   |     no such jam, or anything else below /jam -> 404
   |-- admin-shaped path -> adminState() ---> GET /api/admin/state (+cookie, x-ansekai-admin)
   |     null -> 404
   v
page   ... afterFiles: /api/:path* ----> backend
```

## State and where it lives

No database and no files of its own. Memory: only constants and `process.env`. Files read: `.next/required-server-files.json` (build config, read once at startup by `readBuiltConfig`). Environment: `ANSEKAI_BACKEND_URL`, `PORT`, `HOSTNAME`, `ANSEKAI_TRUST_PROXY`, `ANSEKAI_FRONTEND_SECRET`, `__NEXT_PRIVATE_STANDALONE_CONFIG` (set by `server.mjs`). Site state lives in the backend and is asked on every navigation (`cache: "no-store"`).

## Threads and locks

One node process, one event loop. No locks, no workers. Top-level `await app.prepare()` finishes before listening.

## Failure and recovery

- Backend down or bad answer: `fallbackSite` (setup true, local false, public false) so the site is closed. `adminState` returns `null`, so admin paths give 404.
- No build config: `readBuiltConfig` returns `null`; Next is created without `conf`.
- Process crash: systemd `Restart=always`, `RestartSec=2` (`ansekai-panel.service`).

## Security boundaries

- Trusts: the socket address; `X-Forwarded-For` only if `ANSEKAI_TRUST_PROXY=true`, the socket is loopback, and then only the last entry.
- Checks: incoming `x-ansekai-client` and `x-ansekai-frontend` are always overwritten. The backend accepts them only with the right secret and a local socket (`backend/src/http/server.cpp`).
- Headers on every path: `X-Frame-Options: DENY` and a Content-Security-Policy with `frame-ancestors 'none'`, `base-uri 'self'` and `object-src 'none'`.
- Admin side: gated by `adminState` in `proxy.ts`; every page asks again (`src/app/[admin]/admin-page.tsx`). A session that is locked passes the proxy and only gets the unlock screen.
- The service runs as user `ansekai-web` with `ProtectSystem=strict` and `/etc/ansekai` hidden except the env file.
- API, OAuth and MCP are not gated by the proxy; the backend gates them.

## Performance limits

One backend call per navigation (`/api/site`), two on admin paths and on the page of a jam. Static models, the pictures and videos of the landing, the pictures of the pages, the characters and the logo are cached one week (`max-age=604800`, `stale-while-revalidate=86400`). The pages of `src/lib/pages` are plain HTML from the build; the proxy still asks whether the site is open, `next.config.ts` lets a cache in front keep them for a minute (`public, max-age=0, s-maxage=60`), and a 404 keeps `no-store`. A request of the router of Next (header `RSC`) gets `no-store` too: its answer is data or a redirect under the same address. The landing itself is rendered with every request, without `"use cache"`: React would still have to turn the kept result into HTML. (unclear: any measured numbers; none in code.)

## Tests

No test file covers these four files directly. `npm test` runs only the tests of `src/lib` (the texts of the plans, the interval a card shows, the codes of the app, and that the admin side sends no request past its helper) and of `src/lib/kumi`. The real check is `deploy/test/run.sh` after a deploy change.

## How to add or change

- New top-level page: add its first segment to `pages` in `src/proxy.ts`.
- New page for searches (engine, comparison, guide): no change here, see `src/lib/ARCHITECTURE.md`. A new group of them needs its name in `pageGroups`, a route folder and its name in the two cache rules of `next.config.ts`.
- New admin subpage: add folder `src/app/[admin]/<name>/page.tsx` and add `<name>` to `adminPages`.
- New backend route to forward: add a rewrite (`beforeFiles` to beat the admin catch-all, else `afterFiles`) and extend the `matcher` exclusion if needed.
- New header or cache rule: add to `headers()` in `next.config.ts`.
- New header for the backend: set in `name` in `server.mjs`, read in `backendHeaders` in `src/lib/site-fetch.ts`, and check in the backend.
- Never start with `next start`: it skips stamping. Never pass `hostname` and `port` to `next()` in production (EPROTO behind Caddy).
