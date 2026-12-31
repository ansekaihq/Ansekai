# frontend-root — part 1: the node server, the proxy and the config

## What this part is

Ansekai is a game backend. It has a C++ backend (the "backend", listens on port 4000 by default) and a web panel (the "frontend") written with Next.js. This part is the four files at the root of the frontend: how the panel is started (`server.mjs`), the gate that runs before every page (`src/proxy.ts`), the Next settings (`next.config.ts`) and the package manifest (`package.json`).

Words you need. **main** is the server that owns the panel and the database. A **node** is a server that only runs games; it has no site. The **admin side** is a hidden part of the panel: its home is a secret first path segment (for example `/abc123`), only the signed-in admin who knows the path can see it. **Caddy** is the reverse proxy (web server in front) used in production. **Local** means "the request came from the same machine the server runs on".

The browser only talks to the Next server. Next forwards `/api/...`, `/oauth/...`, `/mcp` and `/mcp/docs` to the C++ backend by rewrites. Before any page renders, `proxy.ts` asks the backend "what is this site's state?" and decides: show setup, show 404, redirect to login, or let the request pass. `server.mjs` stamps every request with the real client address and a shared secret, so the backend can trust who the visitor is.

## How it works from start to finish

```
browser / Caddy
   |
   v
server.mjs  (node http server)
   |  name(request): overwrite x-ansekai-client and x-ansekai-frontend
   v
Next request handler
   |  headers() adds frame + cache headers
   |  rewrites beforeFiles: /oauth, /mcp, /mcp/docs, /.well-known/oauth-*  -> backend
   v
src/proxy.ts  (not run for api/, oauth/, mcp, _next/, static files)
   |  fetchSite()  -> GET backend /api/site
   |  setup? role? public? landing? jam? admin path?
   |  fetchJam()   -> GET backend /api/jam (only for /jam/<name>)
   |  adminState() -> GET backend /api/admin/state
   v
page renders   (or 404 rewrite / redirect)
   |
   |  afterFiles rewrite: /api/:path* -> backend /api/:path*
```

Startup of `server.mjs`: read `--dev`, `PORT` (default 3000), `HOSTNAME` (default 0.0.0.0) and `ANSEKAI_TRUST_PROXY`. In production, read the build config from `.next/required-server-files.json`, put it into `__NEXT_PRIVATE_STANDALONE_CONFIG`, create the Next app with that config, `await app.prepare()`, create the HTTP server, and listen. In dev mode a WebSocket upgrade handler is also attached.

## Files

### `next.config.ts` — Next settings: standalone build, headers, rewrites

Declares the configuration object. It is the default export, typed as `NextConfig`.

#### `backendUrl` (constant)
`process.env.ANSEKAI_BACKEND_URL` or `http://127.0.0.1:4000`. Where the C++ backend lives. Used to build every rewrite destination. The same default is repeated in `src/lib/site-fetch.ts` (`backendUrl`), so both must be changed together if the default ever changes.

#### `nextConfig` (the settings object)
- `output: "standalone"`: a release takes the standalone build, which contains the server and only the packages it needs. This is why `server.mjs` has to hand the config back to Next (see below).
- `cacheComponents: true` and `partialPrefetching: true`: Next 16 features for caching and prefetching parts of pages. (unclear: the exact effect on each page; the code only turns them on.)
- `poweredByHeader: false`: removes the `X-Powered-By: Next.js` header.
- `async headers()`: returns three groups.
  1. For every path (`/:path*`): `X-Frame-Options: DENY` and `Content-Security-Policy: frame-ancestors 'none'; base-uri 'self'; object-src 'none'`. Why: no other site may put a page of this panel in a frame; a hidden frame of the consent page (`/connect`) or the admin side could steal a click. The other two keep a page from pointing its relative addresses at another site and from loading plugins.
  2. For the files below `/models/`, `/landing/`, `/worlds/` and `/characters/` and for `/logo.svg`: `Cache-Control: public, max-age=604800, stale-while-revalidate=86400` (one week, plus one day of serving stale while refreshing). These files (models, the characters, the logo, the pictures and videos of the landing, the pictures of the pages) rarely change and hold no word of any account, so a cache in front may keep them too. Only names with a dot count: `/models/users` is no file, the route `[admin]/users` would match it, and no cache may keep that.
  3. For `/engines/...`, `/compare/...` and `/guides/...`, the pages of `lib/pages`: `Cache-Control: public, max-age=0, s-maxage=60`, so a cache in front may keep a page for a minute and a browser always asks. A request with the header `RSC` gets `no-store` instead. That is the router of Next asking the same address for its data, and the answer is a redirect or data and not the page; a cache that kept it would hand it to everybody. This can't move to `src/proxy.ts`: Next takes that header away before the proxy runs, and without a rule of its own the data would be allowed to stay in a cache for a year.
- `async rewrites()`: returns `beforeFiles`, `afterFiles`, `fallback`.
  - `beforeFiles` (run before pages, so the hidden admin path, which is a catch-all single segment, never swallows them): `/oauth/:path*` to backend `/oauth/:path*`; `/mcp` to backend `/mcp`; `/mcp/docs` to backend `/mcp/docs`; `/.well-known/oauth-authorization-server`; `/.well-known/oauth-protected-resource/:path*`. In production Caddy sends these to the backend directly; the rewrites are for development and for setups without Caddy. (OAuth = login protocol for outside apps; MCP = the tool server for AI assistants.)
  - `afterFiles`: `/api/:path*` to backend `/api/:path*`. This is how the browser reaches the backend API through one address.
  - `fallback`: empty.

Who uses it: Next reads it at build time (`next build`) and at start. In production the built copy is loaded by `server.mjs`.

### `package.json` — name, version, scripts and dependencies

Plain manifest, private package named `frontend`, version `1.25.0` (the main repo version; keep it in step when releasing).

#### Scripts
- `dev`: `node server.mjs --dev`. Runs our own server in development mode (not `next dev`), so the header stamping applies.
- `build`: `next build`.
- `start`: `NODE_ENV=production node server.mjs`. Production start also goes through `server.mjs`. Running `next start` instead would skip the stamping, and the backend would treat every request as a stranger.
- `lint`: `eslint`.
- `test`: `node --test src/lib/*.test.ts src/lib/kumi/*.test.ts`. Runs with the node test runner what is written from the limits of a plan (`plans.test.ts`), the interval a card shows (`billing.test.ts`), what is known of a used code of the app (`app-code.test.ts`), a look through the admin side for requests that go past its helper (`admin-calls.test.ts`), and the tests of Kumi (visual scripting).

#### Dependencies (what they are for)
- `@codemirror/*`, `codemirror`, `@lezer/highlight`: the code editor (for Luau scripts in the panel).
- `@xyflow/react`: node-graph canvas (the Kumi visual editor).
- `box2d3-wasm`, `jolt-physics`: 2D and 3D physics engines compiled to WebAssembly (the Worlds tab and sync checks).
- `lenis`: smooth scrolling.
- `marked`: Markdown to HTML (docs pages, and the engine pages, comparisons and guides).
- `next` 16.4.5, `react` and `react-dom` 19.3.0: the framework. `eslint-config-next` is pinned to the same Next version.
- `three`: 3D rendering (landing models, world view).
- `uqr`: QR code generation (for example the TOTP setup).
Dev dependencies are types, eslint and typescript. (unclear: exactly which page uses each library; this was taken from the names and not traced.)

### `server.mjs` — the node server in front of Next

Starts Next inside our own `http` server. Two jobs: (1) tell the backend where each request really came from, (2) give the standalone build its config. It is an ES module with top-level `await`.

#### `dev`, `port`, `hostname` (constants)
`dev` is true when `--dev` is in the command line. `port` from `PORT` (default 3000), `hostname` from `HOSTNAME` (default `0.0.0.0`).

#### `trustProxy` (constant)
True only if `ANSEKAI_TRUST_PROXY` is exactly `"true"`. Set it when a proxy such as nginx runs on this same machine: then every visitor's socket looks like `127.0.0.1`, so the real address must be taken from `X-Forwarded-For`.

#### `loopback(address)`
Returns true for `127.*`, `::1`, or `::ffff:127.*` (IPv4-mapped IPv6). Used only by `clientOf`. No side effects.

#### `clientOf(request)`
Returns the address string to call the client. Steps: take the socket's remote address (empty string if none); read `x-forwarded-for`. If `trustProxy` is on, the socket is loopback (so the proxy really is local), and the header is a non-empty string, return the LAST entry of the header, trimmed. Reason: the proxy appends the address it saw, so everything before the last entry was written by the visitor and cannot be trusted. Otherwise return the socket address. Example: header `1.2.3.4, 9.9.9.9` with proxy trusted gives `9.9.9.9`. Edge case: if the proxy does not append, the last entry would be whatever the visitor sent (the trust is only as good as the proxy). If `trustProxy` is off, the header is ignored on purpose.

#### `readBuiltConfig()`
Reads `.next/required-server-files.json` next to the file and returns its `config` field. Any error (no build yet, bad JSON) returns `null`. Reads a file; no other side effect.

#### `built` (constant) and the standalone config block
`built` is `null` in dev, else `readBuiltConfig()`. If present, its JSON is stored in `process.env.__NEXT_PRIVATE_STANDALONE_CONFIG`. Why: the standalone build keeps the settings that were used at build time but not the source `next.config.ts` (which Next would normally read), so they are handed over here.

#### `app`, `handle` (constants)
`app = next(...)`. In dev: `{ dev, hostname, port }`. In production: `{ dev, conf: built }` when a build config exists, otherwise `{ dev }`. The comment explains why production does not pass hostname and port: behind Caddy Next takes the Host of each request, and given a hostname and port it would think the site is `127.0.0.1` and fetch its own rewrites and redirects from there as a different site, which fails with `EPROTO` over https. `handle` is the Next request handler. Then `await app.prepare()` readies Next (it also loads env files in dev, which is why `name` reads `process.env` per request rather than at startup).

#### `name(request)`
Mutates the incoming request headers: sets `x-ansekai-client` to `clientOf(request)` and `x-ansekai-frontend` to `process.env.ANSEKAI_FRONTEND_SECRET` (empty string if unset). It always overwrites, so a visitor cannot send these headers and claim to be this machine. The backend believes `x-ansekai-client` only if `x-ansekai-frontend` matches the secret `install.sh` (in `deploy/`) wrote for this machine. The backend reads the secret in `backend/src/core/config.cpp` (`frontend_secret`), hands it to `set_frontend_secret` in `backend/src/main.cpp` (which warns if it is empty), and compares it in `backend/src/http/server.cpp` (constant-time compare, and only when the socket is local). Called for every HTTP request and every dev upgrade.

#### `server` (the HTTP server)
`createServer` callback: call `name(request)`, then `handle(request, response)`. It then listens on `hostname:port` and logs `> Ready on http://...` (shows `localhost` when hostname is `0.0.0.0`).

#### Dev-only upgrade handler
If `dev`: take `app.getUpgradeHandler()` and on `upgrade` events call `name` then the handler. Why: Next hot reload uses WebSocket, and a WebSocket to the API goes through the same rewrite. In production no upgrade handler is installed (unclear: whether production needs any WebSocket through Next; the code installs none).

### `src/proxy.ts` — the gate before every page

Next 16 calls this file `proxy` (formerly "middleware"). It runs before pages render.

#### `missing` (constant)
`"/_/missing"`: a path no page owns. Rewriting to it gives the normal 404 page with a 404 status, so a hidden thing looks the same as a typo.

#### `pages` (constant, Set)
First path segments that have their own real page: empty (home), `dashboard`, `login`, `connect`, `jam`, `setup`, `pay`, `share-image`, `robots.txt`, `sitemap.xml`, `sitemaps`, `llms.txt`, `manifest.webmanifest`, `terms`, `privacy`, `refunds`. Any other single first segment is assumed to be the hidden admin path.

#### `adminPages` (constant, Set)
Second segments below the admin home: `setup`, `landing`, `docs`, `network`, `users`, `plans`, `pre-registrations`, `plan-requests`, `mail`, `jams`, `incidents`, `operations`, `observe`, `stats`.

#### `proxy(request)` (exported, async)
Parameter: a `NextRequest`. Returns a `NextResponse`. Order of decisions:
1. `fetchSite(x-ansekai-client)` from `@/lib/site-fetch`: asks backend `GET /api/site` (no-store). On any failure it returns `fallbackSite`: setup true, local false, public false (a closed site), so a dead backend never opens a private site.
2. Not set up (`!site.setup`): non-local gets a 404 rewrite; local gets `next()` on `/setup`, a redirect to `/setup` elsewhere.
3. `site.role === "node"`: 404 rewrite for everyone.
4. Path is `/setup` and already set up: redirect to `/`.
5. `!site.public && !site.local`: 404 rewrite (private site closed to the internet).
6. Path is `/` and no landing page: redirect to `/login`.
7. Split the path. When the first part is one of `pageGroups` (`engines`, `compare`, `guides`) and there are two or more parts: a path that isn't in `pagePaths`, or a site without a landing, gets the 404 rewrite. A known page passes with the cache header of `next.config.ts`, and with `X-Robots-Tag: noindex, nofollow` when `listed(site)` is false: these pages are built before anybody knows whether the site wants to be found. When the site isn't public, so only this machine sees it, the page gets `private, no-store`: a cache in front would hand it to the internet. One part alone, like `/guides`, is no page and goes on to the next check.
8. The first part is `jam`: only `/jam/<name>` with a clean name (`isSlug`) goes on, and only when `fetchJam(name, client)` doesn't say that there is no such jam. Everything else gets the 404 rewrite. It has to come from here, the page is on its way before it knows its jam. See [the page of a jam](../frontend-jams/part-1.md#the-page-of-a-jam).
9. If there is a first part that is not in `pages` AND (it is the only part, OR it has exactly two parts and the second is in `adminPages`): call `adminState(parts[0], cookie, client)` (`GET /api/admin/state` with header `x-ansekai-admin` set to the path and the visitor's cookie). If it returns null (wrong path, not signed in, error), 404 rewrite.
10. Otherwise `NextResponse.next()`.
Redirects and rewrites are built with `new URL(..., request.url)`. Calls `fetchSite` on each request, so one backend call per navigation (extra one for admin paths and for the page of a jam). Edge case: three or more parts, or a two-part path whose second part is not in `adminPages`, is not checked here (it falls through to Next, where pages or the 404 handle it). A new admin subpage must be added to `adminPages`: without it the page still asks `adminState` by itself and shows nothing, but a guess gets a 200 with the title of the admin side instead of the usual 404.

Helpers from `@/lib/site-fetch` that `proxy` uses (that file is outside this chunk, summary only): `fetchSite(client)` also returns `fallbackSite` when the backend answers with a non-OK status or invalid JSON, merges the answer over `fallbackSite`, and forces `language` to `"en"` if it is not a known language. `backendHeaders(client)` returns `x-ansekai-frontend` (the secret) and `x-ansekai-client`, but only when `client` is not null; with no client it sends neither, so the backend treats the call as a stranger. `adminState(path, cookie, client)` returns the parsed JSON on an OK answer, otherwise `null`. `fetchJam(slug, client)` asks `GET /api/jam`: `null` means that there is no such jam, `undefined` that it can't be told right now, then the page goes on.

#### `config` (exported, Next matcher)
`matcher` with a regex that skips: `api/`, `oauth/`, `mcp` and `mcp/docs` (exact), `.well-known/oauth-`, `_next/`, the files below `characters/`, `models/`, `landing/`, `worlds/` and `draco/`, `logo.svg` and `icon.svg`. Reason: the API, OAuth and MCP have their own gate in the backend, and the public files are only pictures, videos or models. A file is a name with a dot: `/models/users` goes through the proxy like any other path. There is no `favicon.ico`, so it is a missing page and not skipped, else the route `[admin]` would answer it even on a closed site.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `ANSEKAI_BACKEND_URL` | default `http://127.0.0.1:4000` | backend address for rewrites (`next.config.ts`) and fetches (`site-fetch.ts`) |
| `PORT` | default `3000` | port of `server.mjs` |
| `HOSTNAME` | default `0.0.0.0` | listen address |
| `ANSEKAI_TRUST_PROXY` | `"true"` to enable | take client address from `X-Forwarded-For` when the socket is loopback |
| `ANSEKAI_FRONTEND_SECRET` | written by `install.sh` | shared secret sent as `x-ansekai-frontend` |
| `__NEXT_PRIVATE_STANDALONE_CONFIG` | set by `server.mjs` | build config for the standalone server |
| `--dev` | flag | dev mode, hot reload, upgrade handler |
| `x-ansekai-client` | header | real client address |
| `x-ansekai-admin` | header (set in `site-fetch.ts`) | hidden admin path being checked |
| cache for the files of `/models`, `/landing`, `/worlds`, `/characters` and for `/logo.svg` | `max-age=604800`, `stale-while-revalidate=86400` | one week plus one day |
| cache for the pages of `lib/pages` | `max-age=0`, `s-maxage=60` | a minute in a shared cache, `no-store` for a request with `RSC` |
| page headers | `X-Frame-Options: DENY`, `frame-ancestors 'none'; base-uri 'self'; object-src 'none'` | no framing, no other base address, no plugins |
| `missing` | `/_/missing` | 404 target |

## Things that bite

- Always start with `server.mjs` (`npm start` / `npm run dev`). `next start` has no header stamping, so the backend sees a stranger and the panel acts as if from the internet.
- The headers are overwritten on purpose. Never change `name` to keep an incoming value.
- With `ANSEKAI_TRUST_PROXY=true` and a proxy that does not append to `X-Forwarded-For`, a visitor can forge the address. Turn it on only behind a proxy you control on the same machine.
- Backend down means `fallbackSite` and a closed site (404 for non-local). This is deliberate: fail closed.
- `pages` must list every real top-level route. A new top-level page not in this set is treated as a possible admin path and returns 404 unless the admin check passes.
- New admin subpages must be added to `adminPages`.
- OAuth/MCP rewrites live in `beforeFiles` so the catch-all admin segment never takes them. Do not move them to `afterFiles`.
- Production must not pass `hostname` and `port` to `next()` (EPROTO behind Caddy).
- The matcher excludes `api/`: API calls are not gated by the proxy, the backend gates them itself.
- A cache rule for a page must leave out requests with the header `RSC` (`missing` in `headers()`), or one such request puts a redirect in the cache for everybody.
- Static folders in the matcher exclusion (`characters/`, `models/`, `landing/`, `worlds/`, `draco/`) must match the real public folders.

## How to change it

- **Add a new top-level page** (for example `/pricing`): create the page, then add `"pricing"` to the `pages` set in `src/proxy.ts`. If it is a static file in `public/` that needs no gate, add it to the `matcher` exclusion instead.
- **Add a new admin subpage**: create `src/app/[admin]/<name>/page.tsx`, add `<name>` to `adminPages` in `src/proxy.ts`.
- **Add a new backend route to forward**: add a rewrite in `rewrites()` in `next.config.ts` (`beforeFiles` if it must beat the admin catch-all, otherwise `afterFiles`), and add it to the `matcher` exclusion in `proxy.ts` if the proxy must not run for it.
- **Add a new security header or cache rule**: add an object to the array returned by `headers()` in `next.config.ts`.
- **Add another header for the backend**: set it in `name` in `server.mjs`, and read it in `backendHeaders` in `src/lib/site-fetch.ts` plus the backend check.
