# Architecture of the content module

Content gives every game texts in many languages and remote config (named values a developer changes without a new game build). A beginner guide is in [guide/en/backend-content/README.md](../../../guide/en/backend-content/README.md) and every function is explained in [part 1](../../../guide/en/backend-content/part-1.md). This page is the map: parts, flows, state, locks, failures, security, limits, tests, recipes.

Words: **Ansekai** is the game backend platform. **Panel** is its web admin site. **game_id** is the UUID of a game. A **draft** is the editable copy, a **version** is a frozen numbered copy, the **live version** is the one players get, a **bundle** is one language of one version stored as ready JSON. **Transaction** means a database guard that rolls back unless `commit()` is called.

## 1. The parts

| Part | File | Job |
|---|---|---|
| Public header | `backend/include/ansekai/content/content.hpp` | Limits (`kMaxTexts`, ...), enums `Save` and `Publish`, struct `Bundle`, declarations |
| Route header | `backend/include/ansekai/content/routes.hpp` | `add_routes(http::Router&)` |
| Logic and SQL | `backend/src/content/content.cpp` | Validators, `draft`, `save`, `publish`, `rollback`, `delete_version`, `live_bundle` |
| HTTP layer | `backend/src/content/routes.cpp` | Handlers, error mapping, the six route registrations |

Layers, top to bottom:

```
HTTP router (src/http)                 calls the handlers
   |
routes.cpp (anonymous namespace)       login, ownership, JSON parsing, status codes
   |
content.cpp (namespace ansekai::content)   validation, SQL, transactions, no HTTP knowledge
   |
db::Database / db::Transaction (src/db)    PostgreSQL
```

`content.cpp` knows nothing about HTTP. `routes.cpp` knows nothing about SQL. They talk through the `Save` and `Publish` enums, `nlohmann::json`, and `std::optional<Bundle>`.

Outside the module: `src/main.cpp` calls `add_routes` once. `src/oauth/oauth.cpp` lists the panel routes with scopes `data:read` (GET) and `data:write` (POST). `src/mcp/mcp.cpp` has tools (`read_content`, `save_content`, ...) that call the panel routes. `src/games/modules.cpp` lists `content` in `kModules` and in `games::http_only`. `src/site/site.cpp` lists `/api/content` among routes a private site still serves. The web, native, Godot and Unity SDKs call `GET /api/content` (for example `SDKs/web/src/content.ts`).

## 2. Main data flows

### 2.1 Client read (the hot path)

```
SDK: GET /api/content?language=tr_TR   If-None-Match: "abc..."   (game key)
  |
players::add_client_route  -> client_content()
  |  request_access(request, "content")   no / wrong key or module off  -> 401 invalid_key
  |  check_gate(access, peer)             rate limit / ip block         -> its own response (e.g. 429, 403)
  |  clean language ("tr_TR" is not valid -> cut at "_" or "-" -> "tr")
  v
content::live_bundle(thread_connection(), game_id, "tr", "abc...")
  |  query 1: settings JOIN live version JOIN bundles  (one row per language)
  |  choose: same -> same_base -> of_base -> default -> first row
  |  etag equals known_etag ?  yes: body stays empty
  |                            no : query 2 reads the body
  v
  none            -> 404 no_content
  body empty      -> 304, headers ETag + Cache-Control: no-cache, not metered
  body present    -> usage::meter().add_read(game_id, bytes), 200 + same headers
```

### 2.2 Panel write: save

```
POST /api/game/content/save {gameId, texts?, config?, languages?, defaultLanguage?}
  |
panel_save -> panel_body: JSON object? signed in? owns game?  (400 / 401 / 404)
  |
content::save
  1. validate everything (no database)           -> InvalidKey / InvalidLanguage / InvalidValue / TooLarge
  2. Transaction + lock_settings (row lock) ; before = content_bytes
  3. languages / default language UPDATE
  4. texts patch: delete null keys, upsert merge, strip null languages
  5. config patch: delete null keys, upsert
  6. count keys                                  -> TooManyKeys   (rollback)
  7. usage::fits_plan(before, after)             -> StorageFull   (rollback)
  8. changed = true ; commit
  |
200 + fresh draft JSON      (or error_response by enum value)
```

### 2.3 Panel write: publish, rollback, delete

```
publish:  lock -> read draft -> Empty? -> last_version+1 -> INSERT version
          -> per language: build body, > kMaxBundleSize ? TooLarge ; INSERT bundle (etag = sha256 first 32 hex)
          -> live_version = new, changed = false, DELETE versions <= new - kKeptVersions (cascade bundles)
          -> fits_plan ? commit : StorageFull
rollback: lock -> version exists? -> live_version = v, changed = true -> commit
delete:   lock -> is live? Live -> DELETE ... RETURNING -> none? NoSuchVersion -> commit (cascade bundles)
```

Each route answers with a fresh `draft(...)` JSON on success, so the panel needs no second call.

## 3. State and where it lives

Nothing is kept in memory by the module. There is no cache, no global, no thread. All state is in PostgreSQL (tables made by `backend/migrations/128_content.sql`, storage counting by `143_content_storage.sql` and `177_count_by_statement.sql`).

| Table | Holds | Notes |
|---|---|---|
| `content_settings` | One row per game: `languages` (text array, default `{en}`), `default_language`, `live_version` (default 0), `last_version`, `changed` | Created lazily by `lock_settings`. This row is the lock. |
| `content_texts` | Draft texts: `game_id`, `key`, `"values"` jsonb (language to text), `updated_at` | |
| `content_config` | Draft config: `game_id`, `key`, `type` (CHECK: bool, int, float, string, json), `value` jsonb | |
| `content_versions` | Version rows: number, default language, counts, `created_at` | Not counted in storage |
| `content_bundles` | `game_id`, `version`, `language`, `body`, `etag` | Foreign key to versions with `ON DELETE CASCADE` |
| `game_storage.content_bytes` | Bytes of texts, config and bundles | Kept by triggers on the three tables, once for each statement; the module only reads it |

No files and no object store (Kura) are used. Panel docs for the feature are a SQL row (`129_content_docs.sql`).

## 4. Threads and locks

- The client route runs through `add_client_route` (its mode is set there; unclear from this module). The five panel routes are registered with `RouteMode::Blocking`, so they run on worker threads, not on the network loop.
- Each thread uses `db::thread_connection()`, its own database connection. The module never shares a connection between threads and keeps no mutex.
- The only lock is a PostgreSQL row lock: `lock_settings` does `INSERT ... ON CONFLICT DO NOTHING` then `SELECT ... FOR UPDATE` on the game's `content_settings` row. `save`, `publish`, `rollback`, `delete_version` all take it first. Two writers on one game queue up. Writers of different games do not block each other.
- `live_bundle` and `draft` take no lock. `live_bundle` runs two queries without a transaction, so a publish between them can leave an empty body (answered as 304, harmless; the client asks again later).
- No callback runs while a lock is held; the module calls nothing outside SQL and `usage::fits_plan` inside the lock.

## 5. How it fails and recovers

- **Early return in a transaction = rollback.** Every failure after `Transaction` opens (`TooManyKeys`, `StorageFull`, `TooLarge`, `InvalidLanguage` for the default) simply returns without `commit()`. The draft or the new version vanishes as if nothing happened. `last_version` rolls back too.
- **Validation before the database.** `save` checks all input before opening a transaction, so a bad request does no database work.
- **Database exceptions.** The module does not catch them. The router turns `DatabaseError` into 503 `database_unavailable` (when PostgreSQL is away) or 500 `internal_error`. An open `Transaction` rolls back in its destructor.
- **Crash in the middle.** PostgreSQL rolls back the unfinished transaction. There is no half published version.
- **Rollback of a bad publish.** If a publish went live by mistake, `rollback` makes an older version live again (the draft is untouched, `changed` becomes true).
- **Stale answers.** Clients keep the old body until the etag changes. After a rollback the etag goes back to the old version's etag.

## 6. Security boundaries

| Who | What is trusted | What is checked |
|---|---|---|
| Game client | Nothing | Game key and module switch (`request_access`), rate/ban gate (`check_gate`), the `language` query is cleaned and only used as a value |
| Panel user | The session cookie, through `auth::request_user` | JSON content type (`auth::is_json`), body is an object, `gameId` has UUID shape (`is_uuid`), the user owns the game (`games::find_game`), so a stranger gets 404 `game_not_found` |
| MCP / OAuth | Scope in `src/oauth/oauth.cpp` | Same panel routes, same checks |
| Stored data | The database | `jsonb` columns, so reparsing should not fail |

Input checks: `valid_key` (1 to 128 chars, letters, digits, `_`, `.`, `-`, first must be alphanumeric), `valid_language` (lower-case 2 or 3 letter base, parts of 2 to 8 alphanumerics, at most 20 chars), `known_type`, `fits` (value matches its type, floats finite), size limits. Values go to SQL as bind parameters; the one exception is `pg_array`, which builds an array literal with no quotes and is safe only because the languages passed `valid_language`. `split_array` trusts that its input came from PostgreSQL.

Nothing in the bundle is secret: any game with the key can read its own live content. Draft content is never served to clients.

## 7. Performance and limits

| Limit | Value |
|---|---|
| `kMaxTexts` | 5000 text keys per game |
| `kMaxConfig` | 500 config keys per game |
| `kMaxLanguages` | 50 languages |
| `kMaxTextSize` | 4 KiB per text |
| `kMaxConfigSize` | 16 KiB per config value (JSON dump) |
| `kMaxBundleSize` | 2 MiB per language per version |
| `kKeptVersions` | 50 versions |
| key / language / etag | 128 / 20 / 32 chars (private constants in `content.cpp`) |

- Reading is cheap: one join query, plus one body query only when the etag differs. Most client starts end with 304 and read no body.
- Publishing reads the whole draft into memory and builds one body per language, so cost grows with keys times languages. Config is repeated in every language bundle.
- Storage: every kept version stores all its bundles, so up to 50 times the bundle size counts toward cloud saves.
- There is no in-process cache in this module. (Unclear: whether a layer above caches `GET /api/content`.)

## 8. How it is tested

- `backend/tests/e2e/content.py` (Python end-to-end against a running backend):
  - `test_content`: the full life: access errors, validation errors (key, language, value, size, type, languages list), atomic refused save, save, publish, language fallback, etag and 304, weak etag, delete language/key, second version, rollback, delete version, version number never reused, default language changes.
  - `test_content_module`: content as a module (defaults, HTTP only, rate rules 429, ip block/allow 403, `sdkAccess` off).
  - `test_content_storage`: the draft and bundles count in `game_storage.content_bytes`, deleting frees bytes, 403 `storage_full` when the plan is full.
  - Helper: `draft_texts(owner, game_id)`.
- `backend/tests/e2e/native.py` publishes content and reads it through the native SDK.
- SDK side: `SDKs/web/test/content.test.mjs`.
- Test guide: [backend-tests](../../../guide/en/backend-tests/README.md). There is no C++ unit test of the module itself (unclear: none found in `backend/tests`).

## 9. How to add or change

1. **New config type** (say `color`): add it to `known_type` and a branch to `fits` in `content.cpp`. The `type` column has a CHECK in migration 128, so add a new migration with the next number (never edit 128). Update the panel and docs.
2. **Change a limit**: edit the constants in `content.hpp`. Think about plan storage and download size.
3. **New panel action**: write a function in `content.cpp` with `Transaction` then `lock_settings`, declare it in `content.hpp`, add an enum value if needed, map it in `publish_answer` (or the `Save` switch), add a handler in `routes.cpp` using `panel_body` or `panel_version`, register it in `add_routes` with `RouteMode::Blocking`. Also add the route and its scope to `src/oauth/oauth.cpp` if MCP or OAuth should reach it.
4. **Change the language fallback**: edit the selection in `live_bundle` and the comment in `content.hpp`, then update `tests/e2e/content.py`.
5. **Add a field to the client answer**: change the body built in `publish`. Old bundles keep the old shape until republished.
6. **Add a column or table**: new migration with the next number. If it must count toward storage, add triggers for each statement like migration 177.
7. **Add a changelog line** under Unreleased in `CHANGELOG.md` for every feature.
