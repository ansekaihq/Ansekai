# backend-oauth: module index

## What it is

Ansekai is a game backend: a service that gives games accounts, data, rooms, plugins and more. Its web panel lets a signed-in owner manage games. Sometimes a *program* must act for that owner. The first such program is the MCP server (MCP is a protocol that AI assistants use to call tools; it lives at `/mcp`).

`backend-oauth` is the OAuth 2.1 server that lets such a program ask the owner for permission and then hands it a limited token. The token reaches only the panel routes whose "scope" (a named permission like `games:read`) the owner allowed, and only the games the owner chose. All the code is one file: `Ansekai/backend/src/oauth/oauth.cpp`, plus a small header `Ansekai/backend/include/ansekai/oauth/oauth.hpp`.

It runs only on **main** (the central Ansekai server). A **node** (an extra regional server) never accepts OAuth tokens.

## Where it sits

- Called by `Ansekai/backend/src/main.cpp`: `add_routes` once at start.
- Called by `Ansekai/backend/src/auth/routes.cpp`: `oauth_user` when a request has no session cookie. `auth::close_access` in `auth/accounts.cpp` calls `end_all` when a password or an e-mail changes.
- Called by `Ansekai/backend/src/mcp/mcp.cpp`: `route_scope`, `bearer_access`, `reaches_game`, `token_routes`, `issuer`.
- Calls: `auth/crypto` (hashes, random tokens, safe compare), `auth/routes` (`request_user` for the panel cookie), `db` (PostgreSQL), `network/homes` (`request_game`), `site` (is this server a node).
- Browser side: the consent page `frontend/src/app/connect/` and the account page `frontend/src/app/dashboard/account/connected-apps.tsx`.
- Tables come from migrations `095_oauth.sql` and `097_oauth_logos.sql`.

## Files

| File | What it holds | Where in the guide |
|---|---|---|
| `Ansekai/backend/include/ansekai/oauth/oauth.hpp` | `Access`, `TokenRoute` and the 8 public functions | [part-1.md, Files](part-1.md#files) |
| `Ansekai/backend/src/oauth/oauth.cpp` | constants, the 70-route allow-list `kRoutes`, helpers, all endpoints, public functions, `add_routes` | [part-1.md, Files](part-1.md#files) |
| Constants and limits | lifetimes, size limits, prefixes | [part-1.md, Settings](part-1.md#settings-constants-and-limits) |
| Pitfalls | allow-list, never admin, single-use codes, refresh rotation | [part-1.md, Things that bite](part-1.md#things-that-bite) |
| Recipes | add route, add scope, change lifetimes | [part-1.md, How to change it](part-1.md#how-to-change-it) |
| Architecture | flows, state, locks, security, tests | [ARCHITECTURE.md](../../../backend/src/oauth/ARCHITECTURE.md) |

## Key concepts

- **Client**: the program that asks for access. It registers itself (`register_client`).
- **Consent**: the page where the signed-in owner clicks Allow or Deny.
- **Grant**: what one user allowed one client (scopes plus games). One per user and client.
- **Code**: a one-time, 60-second value the program trades for tokens.
- **PKCE (S256)**: the program invents a secret (verifier) and first sends only its hash (challenge). Only the real starter can finish.
- **Access token** (`ansekai_at_`, 1 hour) and **refresh token** (`ansekai_rt_`, 30 days). Only SHA-256 hashes are stored.
- **Family**: all tokens born from one code. Theft detection deletes the whole family.
- **Scope**: a permission. 12 exist in `kScopes`.
- **Allow-list**: `kRoutes`. A panel route not in it can never be reached with a token.

## Reading order for a newcomer

1. Read [part-1.md](part-1.md) "What this part is" and the flow diagram.
2. Read the constants and `kRoutes`.
3. Read the endpoints in order: `register_client`, `authorize`, `request_detail`, `approve`, `token`, then `bearer_access` and `oauth_user`.
4. Read "Things that bite".
5. Read [ARCHITECTURE.md](../../../backend/src/oauth/ARCHITECTURE.md), then the test `backend/tests/e2e/oauth.py`.
