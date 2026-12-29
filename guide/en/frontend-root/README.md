# frontend-root: index

## What this module is

Ansekai is a game backend. A C++ program (the "backend", port 4000 by default) does the real work. A web panel (the "frontend", written with Next.js) lets people see the landing page, sign in and run an admin side.

This module is the four files at the root of the frontend. They are small, but every request passes through them:

- `server.mjs` starts Next inside our own node `http` server. It stamps each request with the real visitor address and a shared secret.
- `src/proxy.ts` is the gate that runs before any page renders. It decides: setup, 404, redirect to login, or pass.
- `next.config.ts` holds the Next settings: standalone build, security and cache headers, and rewrites that forward `/api`, `/oauth`, `/mcp` and `/mcp/docs` to the backend.
- `package.json` holds the name, version, scripts and dependencies.

Words used here. **main** is the server that owns the panel and the database. A **node** is a server that only runs games and has no site. The **admin side** is a hidden part of the panel under a secret first path segment. **Caddy** is the web server in front in production. **Tsunagi** is the io_uring network engine under the backend; it is not used in this module.

## Where it sits

```
browser / Caddy  ->  server.mjs  ->  Next (next.config.ts rewrites, src/proxy.ts)  ->  pages
                                          |
                                          +-> C++ backend: /api/site, /api/admin/state, /api/*, /oauth/*, /mcp, /mcp/docs
```

- Who calls it: the browser, or Caddy in production. The systemd unit `deploy/systemd/ansekai-panel.service` runs `node server.mjs`.
- What it calls: the backend over HTTP, through `fetchSite`, `fetchJam` and `adminState` in `src/lib/site-fetch.ts` (outside this module) and through the rewrites. The proxy also reads the list of the engine pages, comparisons and guides (`src/lib/pages/index.ts`) and `listed` (`src/lib/listing.ts`).

## File table

| File | What it holds | Detail |
|---|---|---|
| `server.mjs` | the node server, client address stamping, standalone config | [part-1, server.mjs](part-1.md#servermjs--the-node-server-in-front-of-next) |
| `src/proxy.ts` | `proxy`, `pages`, `adminPages`, `missing`, matcher `config` | [part-1, proxy.ts](part-1.md#srcproxyts--the-gate-before-every-page) |
| `next.config.ts` | `backendUrl`, headers, rewrites, standalone output | [part-1, next.config.ts](part-1.md#nextconfigts--next-settings-standalone-build-headers-rewrites) |
| `package.json` | scripts, dependencies, version | [part-1, package.json](part-1.md#packagejson--name-version-scripts-and-dependencies) |

The architecture view is in [ARCHITECTURE.md](../../../frontend/ARCHITECTURE.md).

## Key concepts

- **Header stamping.** `server.mjs` always overwrites `x-ansekai-client` and `x-ansekai-frontend`. The backend believes the client address only with the right secret.
- **Fail closed.** If the backend cannot be reached, `fallbackSite` keeps the site closed.
- **Hidden admin path.** Any single first path segment that is not in `pages` is treated as a possible admin path and checked with `adminState`. A wrong guess sees the same 404 as a typo (`/_/missing`).
- **Built pages.** The engine pages, comparisons and guides are finished HTML. The proxy still decides with every request whether they are shown, and a cache in front may keep them for a minute.
- **Rewrites order.** OAuth and MCP rewrites are in `beforeFiles` so the admin catch-all never takes them. `/api` is in `afterFiles`.
- **Standalone build.** A release runs `output: "standalone"`; `server.mjs` hands the build config back to Next.

## Reading order for a newcomer

1. `package.json` (scripts: how it starts).
2. `server.mjs` (what happens to each request first).
3. `src/proxy.ts` (the decisions).
4. `next.config.ts` (headers and rewrites).
5. The "Things that bite" and "How to change it" parts in [part-1.md](part-1.md).
