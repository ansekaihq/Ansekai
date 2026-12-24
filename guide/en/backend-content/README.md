# backend-content: texts in many languages and remote config

## What this module is

Ansekai is a game backend platform. A game developer manages a game in a web panel. The **content** module gives each game two things:

- **Texts in many languages.** For example the key `menu.play` is "Play" in English and "Oyna" in Turkish.
- **Remote config.** Named values such as `max_lives = 3`. The developer changes them without shipping a new game build.

It works as "draft, then publish":

1. The developer edits a **draft** in the panel. Players see nothing yet.
2. The developer presses publish. The draft is frozen into a numbered **version**, and that version becomes **live**.
3. The game client asks for the live version in its language and gets one JSON answer with an **etag** (a short fingerprint of the body). Next time it sends the etag back. If the version did not change, the server answers `304` with no body.

The code is small: two source files and two headers.

## Where it sits in the system

```
Panel (admin site, signed-in owner) --HTTP--> content routes --> content.cpp --> PostgreSQL
Game SDK (web, native, Godot, Unity) --HTTP GET /api/content--> content routes --> content.cpp --> PostgreSQL
MCP tools (read_content, save_content, ...) --> same panel routes (see backend/src/mcp/mcp.cpp)
```

- **Who calls it.** `src/main.cpp` calls `ansekai::content::add_routes` once at startup. After that the HTTP router calls the handlers. The panel and the MCP server (through OAuth scopes `data:read` and `data:write`, listed in `src/oauth/oauth.cpp`) use the panel routes. The game SDKs use `GET /api/content`.
- **What it calls.** `db::Database` and `db::Transaction` (PostgreSQL), `auth::sha256_hex` (the etag), `usage::fits_plan` and `usage::meter()` (storage limit and read counting), `players::request_access`, `players::check_gate` and `players::add_client_route` (game key, rate/ban gate), `auth::request_user` (signed-in user) and `games::find_game` (does this user own the game).
- **A module like the others.** "content" is one of the game modules (`kModules` in `src/games/modules.cpp`). It is HTTP only (`games::http_only`), so it has no WebSocket, WebTransport, TCP or UDP mode.

## Words you need

- **Ansekai**: the whole platform. **Tsunagi**: the io_uring network engine under it. **Kura**: the object store. **Kumi**: the visual and Luau scripting. The content module uses none of them; it is plain HTTP plus SQL.
- **Panel**: the Ansekai web admin site. **game_id**: the UUID of a game. **game key**: the secret a game client sends to prove which game it is.
- **Draft**: the editable copy (tables `content_texts`, `content_config`, `content_settings`).
- **Version**: a frozen, numbered copy of the draft. **Live version**: the one players get.
- **Bundle**: one language of one version, already built as a JSON string and stored, so serving it is a plain read.
- **Etag**: the first 32 hex characters of the SHA-256 of a bundle body.
- **Transaction**: a database guard. If you leave without `commit()`, all changes are rolled back.
- **Cloud saves / plan storage**: the storage limit of a game's plan. Content counts toward it.

## Files

| File | What it holds | Where in the guide |
|---|---|---|
| `backend/include/ansekai/content/content.hpp` | Limits, the `Save` and `Publish` enums, `Bundle`, function declarations | [part 1](part-1.md#ansekaibackendincludeansekaicontentcontenthpp--public-types-limits-and-function-list) |
| `backend/include/ansekai/content/routes.hpp` | `add_routes` declaration | [part 1](part-1.md#ansekaibackendincludeansekaicontentrouteshpp--one-function-to-register-the-routes) |
| `backend/src/content/content.cpp` | All logic and SQL: validation, `draft`, `save`, `publish`, `rollback`, `delete_version`, `live_bundle` | [part 1](part-1.md#ansekaibackendsrccontentcontentcpp--all-content-logic-and-sql) |
| `backend/src/content/routes.cpp` | HTTP handlers for the client route and the five panel routes | [part 1](part-1.md#ansekaibackendsrccontentroutescpp--http-handlers-for-clients-and-the-panel) |

Other sections of [part 1](part-1.md): [how it works](part-1.md#how-it-works-from-start-to-finish), [settings and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

Migrations that make the tables: `backend/migrations/128_content.sql` (tables), `129_content_docs.sql` (the docs page of Content) `143_content_storage.sql` (storage counting) and `177_count_by_statement.sql` (its triggers today). The architecture of the module is in [ARCHITECTURE.md](../../../backend/src/content/ARCHITECTURE.md). The e2e test is `backend/tests/e2e/content.py`.

## Key concepts

- **Draft then publish.** Edits never reach players until publish.
- **Version numbers only grow.** `last_version` never goes back, so a deleted number is never reused. At most 50 versions are kept (`kKeptVersions`).
- **One lock per game.** Every writer locks the game's `content_settings` row first, so two panel actions on one game cannot run together.
- **Language fallback.** Same language, then its base (`tr` for `tr-TR`), then any language of the same base, then the default language. A text missing in a language is filled with the default language's text at publish time.
- **Etag and 304.** The client keeps the body and the etag. Same etag means `304`, no body, no read counted.
- **Storage is counted by the database.** Triggers (migrations 143 and 177), one for each statement, keep `game_storage.content_bytes`; the code only compares before and after with `usage::fits_plan`.

## Reading order for a newcomer

1. [What this part is](part-1.md#what-this-part-is) and [how it works](part-1.md#how-it-works-from-start-to-finish).
2. [content.hpp](part-1.md#ansekaibackendincludeansekaicontentcontenthpp--public-types-limits-and-function-list): the limits and result enums.
3. [content.cpp](part-1.md#ansekaibackendsrccontentcontentcpp--all-content-logic-and-sql): read the validators first, then `save`, `publish`, `live_bundle`.
4. [routes.cpp](part-1.md#ansekaibackendsrccontentroutescpp--http-handlers-for-clients-and-the-panel): see how results become HTTP codes.
5. [Things that bite](part-1.md#things-that-bite) and [how to change it](part-1.md#how-to-change-it).
6. [ARCHITECTURE.md](../../../backend/src/content/ARCHITECTURE.md) for the whole picture, then `backend/tests/e2e/content.py`.
