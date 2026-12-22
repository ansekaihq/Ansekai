# backend-content — part 1: texts and remote config (content.hpp, routes.hpp, content.cpp, routes.cpp)

## What this part is

Ansekai is the game backend platform. A game developer uses a web panel to manage a game. This module gives each game two things: **texts in many languages** (for example `menu.play` = "Play" in English and "Oyna" in Turkish) and **remote config** (named values like `max_lives = 3` that the developer can change without shipping a new game build).

The model is "draft, then publish". The developer edits a **draft** in the panel. Nothing changes for players while the draft is edited. When the developer presses publish, the draft is frozen into a numbered **version**. That version becomes the **live** version. Game clients (the game running on a player's device) ask for the live version in their language and get one JSON answer. The answer carries an **etag** (a short fingerprint of the body). The client sends the etag back next time. If nothing changed, the server answers "304 Not Modified" with no body, which saves bandwidth.

Project words used here. **Panel** = the Ansekai web admin site where the game owner works. **game_id** = the UUID of one game. **Database** = the project's PostgreSQL wrapper (`ansekai::db::Database`). **Transaction** = a database transaction guard: if you leave the scope without `commit()`, everything is rolled back. **Cloud saves / plan storage** = each game has a storage limit from its plan; Content counts toward it, like Player Data does. **Bundle** = one language of one version, already built as a JSON string and stored in the database, so serving it is a plain read.

The module has four files: the public header `content.hpp` (types, limits, function declarations), `routes.hpp` (one function to register routes), `content.cpp` (all the logic and SQL) and `routes.cpp` (HTTP handlers).

## How it works from start to finish

```
PANEL (signed-in owner)                      GAME CLIENT (SDK, uses a game key)
  GET  /api/game/content?id=GAME               GET /api/content?language=tr-TR
  POST /api/game/content/save                     + If-None-Match: "etag"
  POST /api/game/content/publish                         |
  POST /api/game/content/rollback                        v
  POST /api/game/content/versions/delete       client_content()
        |                                        - request_access(request,"content")
        v                                        - check_gate
  panel_game()  (user owns game?)                - normalize language
  panel_body()  (JSON, signed in, owns game)     - live_bundle()  -> 404 / 304 / 200
        |                                        - meter().add_read(bytes)
        v
  content::save / publish / rollback / delete_version
        |   (each: Transaction + lock_settings row lock)
        v
  tables: content_settings, content_texts, content_config,
          content_versions, content_bundles
```

Order of a normal life:

1. The owner calls `save` with texts, config, languages. The draft tables (`content_texts`, `content_config`) and `content_settings` change. `changed` is set to true.
2. The owner calls `publish`. The code reads the whole draft, makes one JSON bundle per language, stores them in `content_bundles`, adds a row to `content_versions`, sets `live_version`, sets `changed = false`, and deletes old versions.
3. A client calls `GET /api/content`. `live_bundle` picks the best language and returns the stored body, or only the etag if the client already has it.
4. `rollback` makes an older version live again (the draft is untouched, `changed` becomes true). `delete_version` removes an old non-live version.

Every writer takes a row lock on the game's `content_settings` row first (`lock_settings`), so two panel actions on the same game never run at the same time.

## Files

### `Ansekai/backend/include/ansekai/content/content.hpp` — public types, limits and function list

Header comment: texts in many languages and remote config of a game; the panel edits a draft, a publish freezes it into a version, every client gets the live version of its language in one answer. It includes only `ansekai/db/database.hpp` and forward declares nlohmann json (`json_fwd.hpp`), so including it stays cheap. Everything is in `namespace ansekai::content`.

#### `kMaxTexts`
`inline constexpr int` = 5000. The most text keys one game can have in its draft. Checked in `save`; over it gives `Save::TooManyKeys`.

#### `kMaxConfig`
`inline constexpr int` = 500. The most config keys per game. Same check as above.

#### `kMaxLanguages`
`std::size_t` = 50. The most languages in a game's language list. Used by `read_languages`.

#### `kMaxTextSize`
`std::size_t` = 4 * 1024 (4 KiB). The largest single text (one key in one language). Used by `check_texts`; over it gives `Save::TooLarge`.

#### `kMaxConfigSize`
`std::size_t` = 16 * 1024 (16 KiB). The largest single config value, measured as the length of its JSON dump. Used by `check_config`.

#### `kMaxBundleSize`
`std::size_t` = 2 MiB. One language of one version, which is the most a game downloads. Checked in `publish`; over it gives `Publish::TooLarge`.

#### `kKeptVersions`
`int` = 50. How many versions are kept. At a publish, versions numbered `<= newVersion - 50` are deleted. The header comment says the live version always stays. This holds: `publish` makes the new version live and the new version is never `<= newVersion - 50`; `delete_version` refuses the live one; `rollback` deletes nothing.

#### `enum class Save`
The result of `save`. Values: `Done`, `InvalidKey` (bad key name), `InvalidLanguage`, `InvalidValue` (a text that is not text, or a config value that does not fit its type), `TooLarge`, `TooManyKeys`, `StorageFull` (the draft grew past the plan's cloud saves). Returned by `save`; turned into HTTP errors by `panel_save`.

#### `enum class Publish`
The result of `publish`, `rollback` and `delete_version` (one enum shared by three actions). Values: `Done`, `Empty` (nothing to publish), `TooLarge` (a language bundle bigger than `kMaxBundleSize`), `NoSuchVersion`, `Live` (the live version cannot be deleted), `StorageFull` (new bundles do not fit the plan). Turned into HTTP errors by `publish_answer`.

#### `struct Bundle`
What a game client gets. Fields: `language` (the language actually served, not always the one asked for), `etag`, `body` (JSON with version, language, texts and config; empty when the client already has this etag). Returned by `live_bundle`.

#### `valid_key(std::string_view)`
Declaration. Is the text a good key for a text or config value. Defined in content.cpp.

#### `valid_language(std::string_view)`
Declaration. Is the text a good language such as `en`, `tr`, `pt-BR`.

#### `known_type(std::string_view)`
Declaration. Is the text one of the config types.

#### `draft(Database&, const std::string& game_id)`
Declaration. Returns the draft, the versions and which is live, as JSON, for the panel.

#### `save(...)`
Declaration. Change the draft in one step; nothing changes if one part is wrong. The header documents the shapes: `texts` is `{key: {language: text or null}}` or `{key: null}` to delete the key (a language set to null deletes only that language); `config` is `{key: {type, value}}` or `{key: null}`; `languages` is the list and `default_language` is one of them. Both may be missing (null).

#### `publish(Database&, game_id, int& version)`
Declaration. Freeze the draft into a new version and make it live. `version` is an out parameter that receives the new number.

#### `rollback(Database&, game_id, int version)`
Declaration. Make an older version live again.

#### `delete_version(Database&, game_id, int version)`
Declaration. Delete a version that is not live.

#### `live_bundle(Database&, game_id, language, known_etag)`
Declaration. Returns `std::optional<Bundle>`: the live version for the language, or empty while nothing was published. Language fallback order (from the header): same language, then its base (like `tr` for `tr-TR`), then any language of the same base, then the default one. The body is only read when `known_etag` is not the answer's etag.

### `Ansekai/backend/include/ansekai/content/routes.hpp` — one function to register the routes

Includes `ansekai/http/router.hpp`.

#### `add_routes(http::Router&)`
Declaration. Adds the client route `/api/content` and the panel routes under `/api/game/content`. Called once from `src/main.cpp` (`ansekai::content::add_routes(server.router())`).

### `Ansekai/backend/src/content/content.cpp` — all content logic and SQL

The file starts with using-declarations (`Bundle`, `Publish`, `Save`, `Database`, `Row`, `Transaction`, `json`). It includes `ansekai/auth/crypto.hpp` (for `sha256_hex`) and `ansekai/usage/usage.hpp` (for `fits_plan`). It has three file-level constants and two anonymous namespaces of private helpers, then the public functions.

SQL tables used (names only as seen in the code): `content_settings` (one row per game: `languages` text array, `default_language`, `live_version`, `last_version`, `changed`), `content_texts` (`game_id`, `key`, `"values"` jsonb of language to text, `updated_at`), `content_config` (`game_id`, `key`, `type`, `value` jsonb, `updated_at`), `content_versions` (`game_id`, `version`, `default_language`, `texts` count, `config` count, `created_at`), `content_bundles` (`game_id`, `version`, `language`, `body`, `etag`), and `game_storage.content_bytes` (read-only here). The migrations that make them are `Ansekai/backend/migrations/128_content.sql` (tables; `content_bundles` has a foreign key to `content_versions` with `ON DELETE CASCADE`; `content_config.type` has a CHECK for the five types; `languages` defaults to `{en}`, `live_version` to 0) and `Ansekai/backend/migrations/143_content_storage.sql` (adds `game_storage.content_bytes` and row triggers on `content_texts`, `content_config` and `content_bundles` that keep it up to date; `content_versions` rows are not counted themselves).

#### `kMaxKeySize`
`constexpr std::size_t` = 128. The longest key name.

#### `kMaxLanguageSize`
`constexpr std::size_t` = 20. The longest language tag.

#### `kEtagSize`
`constexpr std::size_t` = 32. The etag is the first 32 hex characters of the SHA-256 of the body.

#### `lower(std::string_view)` (private)
Returns a lower-case copy of the text, ASCII via `std::tolower`. Used by `read_languages`, `base_of` and `live_bundle`.

#### `base_of(std::string_view language)` (private)
Returns the part before the first dash, lower-cased. `base_of("en-US")` is `"en"`. With no dash it is the whole text lower-cased. Used by `live_bundle`.

#### `fits(std::string_view type, const json& value)` (private)
Does a config value fit its declared type. `bool` needs a JSON boolean; `int` needs an integer number; `float` needs any number that is finite (no NaN or infinity); `string` needs a string; any other type name (that is `json`) accepts anything except null. Called by `check_config` after `known_type`. Example: type `int`, value `3.5` is refused; value `3` is accepted.

#### `lock_settings(Database&, game_id)` (private)
Makes sure the game has a `content_settings` row (`INSERT ... ON CONFLICT DO NOTHING`, so a first-time game gets defaults) and then runs `SELECT ... FOR UPDATE` on it. Inside a transaction this is a lock: other writers of the same game wait. Called first in `save`, `publish`, `rollback`, `delete_version`. Must be called inside a `Transaction`.

#### `check_texts(const json& texts)` (private)
Validates the `texts` patch before any database work. Null is fine (nothing to do). It must be an object, otherwise `InvalidValue`. For each key: `valid_key` or `InvalidKey`. A null value (delete the key) is fine. Otherwise it must be an object (`InvalidValue`); for each language: `valid_language` or `InvalidLanguage`; the text must be null or a string (`InvalidValue`); a string over `kMaxTextSize` bytes is `TooLarge`. Returns `Save::Done` when all is good.

#### `check_config(const json& config)` (private)
Same idea for config. Null is fine; non-object is `InvalidValue`. Each key must pass `valid_key`. A null item deletes the key. Otherwise the item must be an object with a string `type` that passes `known_type` and a `value` that passes `fits`, else `InvalidValue`. If the value's JSON dump is over `kMaxConfigSize`, `TooLarge`.

#### `read_languages(const json& languages)` (private)
Turns the JSON list of languages into `std::optional<std::vector<std::string>>`. Empty optional means wrong. Wrong cases: not an array, empty array, more than `kMaxLanguages`, an item that is not a string, an item failing `valid_language`, or a duplicate (compared lower-cased through a `std::set`). The original spelling is kept in the list (`pt-BR` stays `pt-BR`). Note: `valid_language` demands a lower-case base, so `PT-br` fails, but `pt-BR` passes.

#### `pg_array(const std::vector<std::string>&)` (private)
Builds a PostgreSQL text array literal like `{en,tr,pt-BR}`. It adds no quotes, which is safe only because the languages were checked by `valid_language` (letters, digits, dash). Do not feed it unchecked text.

#### `split_array(const std::string&)` (private)
The reverse: turns `{en,tr}` into a vector. It cuts off the first and last character (the braces) with no check, so the input must be a real array text from PostgreSQL. An empty array `{}` gives an empty vector. Quoted elements are not handled (languages never need quotes).

#### `content_bytes(Database&, game_id)` (private, second anonymous namespace)
Reads `game_storage.content_bytes` for the game: how many bytes Content uses, "as the triggers of the database count it" (the database counts it itself; this code only reads). Returns 0 when there is no row. Used by `save` and `publish` to compare before and after.

#### `valid_key(std::string_view key)`
A good key: not empty, at most 128 characters, the first character is a letter or digit, and every character is a letter, digit, `_`, `.` or `-`. Examples: `menu.play` ok, `.hidden` not ok, `a b` not ok. Called by `check_texts`, `check_config`. Note the character tests use `std::isalnum` on unsigned char (locale dependent in theory, ASCII in practice).

#### `valid_language(std::string_view language)`
A good language tag. Not empty and at most 20 characters. The base (text before the first dash) must be 2 or 3 characters, all `a` to `z` lower-case. Then each dash-separated part must be 2 to 8 characters of letters or digits. Examples: `en`, `tr`, `pt-BR`, `zh-Hans-CN` pass; `EN`, `e`, `en-`, `en-U` fail. Called by the checks, `read_languages`, `save`, and by `client_content`.

#### `known_type(std::string_view type)`
True for `bool`, `int`, `float`, `string`, `json`. These are the config types.

#### `draft(Database&, game_id)`
Builds the panel's view of the game as JSON. It reads `content_settings`, all `content_texts` (ordered by key), all `content_config` (ordered by key) and all `content_versions` (newest first). Output fields: `languages` (array, `["en"]` if the game has no settings row yet), `defaultLanguage` (`"en"` if no row), `liveVersion` (0 if none), `changed` (true if the settings `changed` flag is `t`), `texts` (list of `{key, values}`), `config` (list of `{key, type, value}`), `versions` (list of `{version, texts, config, createdAt, live}`; `createdAt` is formatted in UTC as `YYYY-MM-DDTHH:MM:SSZ`; `live` is true for the live one). Side effects: database reads only. Callers: `panel_draft`, and every panel write route answers with a fresh draft. Edge case: `json::parse` of stored text could throw if the database held bad JSON; it is jsonb so it should not.

#### `save(Database&, game_id, texts, config, languages, default_language)`
Changes the draft atomically.

1. Validate everything without touching the database: `check_texts`, `check_config`, the language list (`read_languages`, if not null), and the default language (null, or a valid language string). Failures return early with the matching `Save` value.
2. Open a `Transaction`, `lock_settings`, remember `before = content_bytes(...)`.
3. If a list or a default language was given: read the current settings, compute the new list (given one, or the old one) and the chosen default (given one, or the old one). If the chosen default is not in the list: when the default was named explicitly the call fails with `InvalidLanguage`; otherwise (the old default fell off the list) the first language of the list becomes the default. Then `UPDATE content_settings` with `pg_array`.
4. Texts patch (if a non-empty object): three SQL steps. First delete keys whose value is JSON null. Then insert/merge objects: `ON CONFLICT DO UPDATE SET "values" = old || new` so languages are merged per key. Then `jsonb_strip_nulls` on the touched keys so languages set to null disappear.
5. Config patch: delete null keys, then upsert (type and value replaced) for objects.
6. Count keys; if texts > `kMaxTexts` or config > `kMaxConfig`, return `TooManyKeys` (the transaction is dropped without commit, so it rolls back).
7. `ansekai::usage::fits_plan(database, game_id, before, after)`; if false, `StorageFull` (rolled back). The database triggers already counted the new bytes, so the check reads them after.
8. Set `changed = true` and commit.

Returns `Save::Done` on success. Important: any early return after the transaction opens rolls back, so "nothing changes if one part is wrong" holds. Example: `save(db, g, {"menu.play": {"tr": "Oyna"}}, null, null, null)` adds Turkish to that key and keeps its other languages.

#### `publish(Database&, game_id, int& version)`
Freezes the draft.

1. `Transaction`, `lock_settings`, `before` bytes, read `languages` and `default_language` (call it `fallback`), read all texts and all config.
2. If both are empty, return `Publish::Empty`.
3. Build `config` as one JSON object (key to value) and parse each text row's values into `parsed`.
4. Get the new number: `UPDATE content_settings SET last_version = last_version + 1 ... RETURNING last_version`. `version` is set to it. Numbers never repeat, even after deletes, because `last_version` only grows.
5. Insert the `content_versions` row with the default language and the counts of texts and config.
6. For each language in the list, build `bundle_texts`: for each key use the language's text; if missing use the default language's text; if missing in both, the key is left out. The body is `{"version", "language", "texts", "config"}` dumped to string. If longer than `kMaxBundleSize`, return `Publish::TooLarge` (rolled back). Insert into `content_bundles` with etag = first `kEtagSize` hex chars of SHA-256 of the body.
7. Set `live_version` to the new version and `changed = false`. Delete versions `<= version - kKeptVersions` (their bundles go with them through the `ON DELETE CASCADE` foreign key in migration 128, and the bundle trigger of migration 143 lowers `content_bytes`).
8. `fits_plan` with before and after bytes; if false, `StorageFull` (rolled back, so the new version also vanishes). Otherwise commit and return `Done`.

The `version` out parameter is set at step 4, so it holds the new number even when a later step returns `TooLarge` or `StorageFull` (and the transaction is rolled back, so that number is not used; `last_version` rolls back too). Note that config is the same in every language bundle. Cost: it reads the entire draft into memory, so cost grows with the number of keys times languages.

#### `rollback(Database&, game_id, int version)`
Takes the lock, checks the version exists (`NoSuchVersion` if not), then sets `live_version` to it and `changed = true` (because the draft now differs from what is live). The draft itself is not touched. Commit, return `Done`. Rolling back to the version that is already live is allowed and only sets `changed`.

#### `delete_version(Database&, game_id, int version)`
Takes the lock. If the version is the live one return `Publish::Live`. Then `DELETE FROM content_versions ... RETURNING 1`; if no row came back, `NoSuchVersion`. Commit, `Done`. The bundles of the version are not deleted here in SQL; the `ON DELETE CASCADE` foreign key of `content_bundles` removes them (migration 128).

#### `live_bundle(Database&, game_id, language, known_etag)`
Serves a client.

1. One join query: `content_settings` joined to the live `content_versions` row and its `content_bundles` rows. Returns one row per language (columns: language, etag, version default language, version number). If there are no rows (never published, or no live version), return `std::nullopt`.
2. Compute `wanted` = lower-cased request, `base` = its base. Loop over rows and remember the first match for each rule: `same` (language equals wanted), `same_base` (language equals the wanted base, e.g. wanted `tr-TR`, have `tr`), `of_base` (a language whose own base equals wanted base, e.g. have `tr-CY`), and `fallback` (the language that is the version's default; this one is not "first" guarded, so the last matching row wins, but only one row equals the default).
3. Choose in order: `same`, `same_base`, `of_base`, `fallback`, else the first row. An empty `language` string gives an empty base, so `of_base` never matches and the default language is used.
4. Make `Bundle{language, etag, ""}`. Only if its etag differs from `known_etag` run a second query to read the `body`.
5. Return the bundle. An empty body in the result therefore means "client already has it".

Side effects: reads only. Caller: `client_content`. Edge: if the body row vanished between the two queries the body is empty and the caller will answer 304 (tiny race).

### `Ansekai/backend/src/content/routes.cpp` — HTTP handlers for clients and the panel

Includes the auth routes (for `request_user`, `is_json`), the players routes (`request_access`, `check_gate`, `add_client_route`), `games/modules.hpp` (`find_game`), and `usage/usage.hpp` (the meter). All handlers are in an anonymous namespace; only `add_routes` is public. Panel routes use `RouteMode::Blocking` (they may run slow database work on a worker thread, not the network loop). They use `ansekai::db::thread_connection()`, the database connection of the current thread.

#### `is_uuid(std::string_view)` (private)
True when the text is 36 characters with dashes at positions 8, 13, 18, 23 and hex digits elsewhere. It only checks the shape, not the version bits. Used by `panel_game` so that a junk id never reaches SQL.

#### `text_field(const json& body, const char* name)` (private)
Returns the field as a string, or an empty string if missing or not a string. Used to read `gameId`.

#### `field_or_null(const json& body, const char* name)` (private)
Returns the field as JSON, or JSON null when missing. This is how `save` knows a part was "not sent".

#### `known_etag(const Request&)` (private)
Reads the `If-None-Match` header and removes a leading `W/` (weak marker) and the surrounding double quotes. Returns the bare etag. A header without quotes is returned as is.

#### `client_content(const Request&)` (private)
The client route handler.

1. `players::request_access(request, "content")` checks the game key and that the game has the "content" module (a module is a feature switch of a game). No access gives 401 `invalid_key`.
2. `players::check_gate(*access, request.peer)` (rate or ban gate per peer; its internals are not in this chunk). A non-zero status response is returned as is.
3. Read `language` from the query. If it is not empty and not a valid tag, cut it at the first `_` or `-` and lower-case it (so `en_US` becomes `en`). Note: this also cuts `EN-us` to `en`.
4. `live_bundle` with the game's connection. No bundle gives 404 `no_content`.
5. Headers: `ETag: "<etag>"` and `Cache-Control: no-cache` (the client may store but must revalidate every time).
6. If the body is empty return status 304 with no body. Otherwise count the body size as a read in the usage meter (`meter().add_read(game_id, bytes)`) and return 200 with the body. 304 answers are not metered.

#### `panel_game(const Request&, const std::string& game)` (private)
Returns the game id when the signed-in user owns the game. It needs a signed-in user (`auth::request_user`), a UUID-shaped id, and `games::find_game(connection, user->id, game)` to find it. Otherwise empty.

#### `panel_body(const Request&, Response& refused)` (private)
Common start of every panel POST. Parses the body as JSON without exceptions. Fails with 400 `invalid_request` if the request is not JSON content type (`auth::is_json`) or the body is not an object; 401 `not_signed_in`; 404 `game_not_found` (via `panel_game` on the `gameId` field). On a failure it fills `refused` and returns empty; on success it returns the JSON body. (Note: the check order means a bad JSON beats a missing login.)

#### `panel_draft(const Request&)` (private)
`GET /api/game/content?id=GAME`. 401 if not signed in, 404 if the game is not the user's, else the draft JSON from `content::draft`.

#### `panel_save(const Request&)` (private)
`POST /api/game/content/save`. Body fields: `gameId`, and optional `texts`, `config`, `languages`, `defaultLanguage`. Calls `content::save` and maps results: `InvalidKey` 400 `invalid_key_name`; `InvalidLanguage` 400 `invalid_language`; `InvalidValue` 400 `invalid_value`; `TooLarge` 413 `value_too_large`; `TooManyKeys` 403 `too_many_keys`; `StorageFull` 403 `storage_full`. On `Done` it answers with the fresh draft.

#### `publish_answer(Publish)` (private)
Maps a non-Done `Publish` to an error: `Empty` 409 `nothing_to_publish`; `TooLarge` 413 `content_too_large`; `NoSuchVersion` 404 `version_not_found`; `Live` 409 `version_live`; `StorageFull` 403 `storage_full`. `Done` returns an empty default `Response` (callers never use that path).

#### `panel_publish(const Request&)` (private)
`POST /api/game/content/publish`, body `{gameId}`. Calls `content::publish`. On Done answers with the new draft (which includes the live version), otherwise `publish_answer`.

#### `version_of(const json& body)` (private)
Reads `version` as an integer between 1 and `INT32_MAX`. Returns empty otherwise (missing, float, string, 0, negative, too big).

#### `panel_version(const Request&, Publish (*change)(Database&, const std::string&, int))` (private)
Shared code for rollback and delete. After `panel_body` it reads the version (400 `invalid_version` if wrong), calls `change`, and answers with the draft on Done or `publish_answer` otherwise. The function pointer is `content::rollback` or `content::delete_version`.

#### `panel_rollback(const Request&)` and `panel_delete_version(const Request&)` (private)
One-line wrappers calling `panel_version` with `content::rollback` or `content::delete_version`.

#### `add_routes(Router&)`
Registers the routes (called once at startup from `main.cpp`):

| Method | Path | Handler | Mode |
|---|---|---|---|
| GET | `/api/content` | `client_content`, through `players::add_client_route` | set by `add_client_route` (not in this chunk) |
| GET | `/api/game/content` | `panel_draft` | Blocking |
| POST | `/api/game/content/save` | `panel_save` | Blocking |
| POST | `/api/game/content/publish` | `panel_publish` | Blocking |
| POST | `/api/game/content/rollback` | `panel_rollback` | Blocking |
| POST | `/api/game/content/versions/delete` | `panel_delete_version` | Blocking |

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxTexts` | 5000 | Most text keys per game |
| `kMaxConfig` | 500 | Most config keys per game |
| `kMaxLanguages` | 50 | Most languages per game |
| `kMaxTextSize` | 4 KiB | Largest one text |
| `kMaxConfigSize` | 16 KiB | Largest one config value (JSON dump) |
| `kMaxBundleSize` | 2 MiB | Largest one language bundle of a version |
| `kKeptVersions` | 50 | Versions kept; older ones deleted at publish |
| `kMaxKeySize` (cpp) | 128 | Longest key name |
| `kMaxLanguageSize` (cpp) | 20 | Longest language tag |
| `kEtagSize` (cpp) | 32 | Hex characters of the SHA-256 used as etag |
| Config types | bool, int, float, string, json | Allowed `type` values |
| Module name | `"content"` | Name checked by `request_access` for clients |

## Things that bite

- **Lock first.** Every writer calls `lock_settings` right after opening the `Transaction`. If you add a new writer, do the same or you will race with publish.
- **No commit means rollback.** Early `return` inside a transaction rolls back. In `publish`, the `StorageFull` and `TooLarge` returns discard the whole new version on purpose.
- **Check storage after the change.** `fits_plan` is called after the SQL ran, because database triggers (migration 143) count the bytes; reading `before` must happen before any change.
- **`pg_array` does not quote.** Only pass languages that passed `valid_language`.
- **`split_array` trusts its input** and strips the first and last char; never pass anything but a PostgreSQL array text.
- **Language case.** `valid_language` demands a lower-case base. Lookups in `live_bundle` are case-insensitive, but the stored list keeps the spelling given. `read_languages` rejects duplicates ignoring case, but `save` compares the default with `std::ranges::find` (case-sensitive), so `default_language` must match the list's spelling exactly.
- **Missing text falls back to the default language at publish time,** not at read time. Changing the default language later does not change old bundles.
- **Config is repeated in every language bundle,** so a large config times many languages can reach `kMaxBundleSize`.
- **Publish and the 50-version rule.** A publish deletes versions `<= new - 50`. The new version is live at that moment, so the live one is never deleted. The delete route refuses the live one, and rollback deletes nothing. Rollback can only target a version that still exists.
- **One enum for three actions.** `Publish` is returned by publish, rollback and delete, so `Empty` and `TooLarge` only come from `publish`.
- **Tiny 304 race** in `live_bundle` (see its entry).
- **Panel check order** in `panel_body`: JSON shape is checked before login, so an unauthenticated bad request gets 400 not 401.
- **Language cleaning in `client_content`** lower-cases and keeps only the first part for malformed tags; the SDK may send `en_US` style device locales.
- **Blocking routes** use `thread_connection()`; do not hold that reference across threads.

## How to change it

1. **Add a new config type** (for example `"color"`): add the name to `known_type` in `content.cpp`, add a branch to `fits` with its check, update the panel UI and docs. Existing stored rows are unaffected. The `type` column of `content_config` has a CHECK constraint (`bool`, `int`, `float`, `string`, `json`) in `migrations/128_content.sql`, so a new type needs a new migration (never edit 128; add the next number).
2. **Change a limit** (more texts, bigger bundle): edit the constants in `content.hpp`. Check the plan storage effect and the SDK download size. `kKeptVersions` also affects storage because each version stores all language bundles.
3. **Add a new panel action** (for example "duplicate a version"): add a function in `content.cpp` that opens a `Transaction`, calls `lock_settings`, does the work and commits; declare it in `content.hpp`; add a `Publish` value if it needs a new error; map the value in `publish_answer`; write a handler in `routes.cpp` with `panel_body` (or `panel_version` if it takes a version); register it in `add_routes` with `RouteMode::Blocking`.
4. **Change the language fallback order**: edit the selection lines in `live_bundle` (`same`, `same_base`, `of_base`, `fallback`) and the matching comment in `content.hpp`. Update `Ansekai/backend/tests/e2e/content.py` which tests the module.
5. **Add a field to the client answer**: change the JSON built in `publish` (the `body`). Old bundles keep the old shape until republished, and the etag will change on the next publish only.
