# Architecture: dashboard game Content page

Path: `Ansekai/frontend/src/app/dashboard/games/[gameId]/content`. Detailed per-symbol notes: [guide part-1](../../../../../../../guide/en/frontend-dashboard-game-content/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-content/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is

The Content page of a game in the Ansekai panel. The owner edits localized texts and remote config in a draft and publishes versions. It is a thin client over the backend routes in `Ansekai/backend/src/content/routes.cpp`.

## Parts and how they talk

```
page.tsx            server component, awaits params, getGame(), redirect if missing
  Content           title + ModuleSettings (if game.modules.content) + subtitle
  ContentPage       <Suspense fallback={null}> around Content
     |
     v  props: gameId
content-editor.tsx  "use client"
  ContentEditor     state + send() + all actions + render
    TextCell        one textarea (key x language), saves on blur
    ConfigRow       one config row, typed input, saves on change/blur
    ConfirmDialog   publish / rollback / delete confirm (shared UI)
  helpers           parseCsv, csvCell, readValue, shownValue, languageName
content.module.css  styles ("own"); game.module.css is shared ("styles")
```

## Main data flows

Load:
```
mount/gameId change -> GET /api/game/content?id=<gameId> (AbortController)
   ok  -> setDraft(Draft)
   err -> failed=true -> "Couldn't load the content." (reload page to retry)
```

Edit (any change):
```
TextCell blur / ConfigRow / addKey / addLanguage / chips
   -> save(patch) -> send("save", patch)
   -> POST /api/game/content/save {gameId, ...patch}
   -> backend returns the WHOLE Draft -> setDraft(answer)
   -> render recomputes percent, missing, table, versions
   error: answer.error -> errors[code] or generic text -> `problem`
```

CSV import:
```
file -> parseCsv -> header check (languagePattern) -> groups of importRows (1000)
   group 0: save({texts, languages: [...old, ...added]})
   group n: save({texts})
   stop at first failed group (earlier groups stay saved)
```

Publish / rollback / delete version: `send("publish"|"rollback"|"versions/delete", ...)` behind a `ConfirmDialog`; `busy` is true meanwhile; the answer replaces the draft.

## State and where it lives

- Browser memory (React state in `ContentEditor`): `draft`, `failed`, `tab`, `filter`, `newKey`, `newLanguage`, `problem`, `busy`, `asking`, `chosen`, `everyLanguage`, `onlyMissing`, `allVersions`, `status`; ref `file`. `TextCell` and `ConfigRow` keep only the text being typed.
- The real data (draft, versions, live pointer) lives in the backend database; this module stores nothing in files, cookies or localStorage.
- Export builds a Blob in memory and downloads it as `texts.csv` / `texts-sample.csv`.

## Threads and locks

Browser single thread. No locks. Requests are not serialized: two quick saves can be in flight. `busy` guards only publish, rollback, delete version and CSV import. The load effect aborts its request on cleanup. Last answer wins in `setDraft` (unclear: whether the backend orders concurrent saves; see the backend ARCHITECTURE).

## How it fails and recovers

- Load failure: message, no retry button; reload the page.
- POST failure (non-OK, empty or non-JSON answer, network): `problem` shows `errors[code]` or "Couldn't save that. Try again."; draft unchanged; the typed text stays in the cell.
- Invalid typed config value: `ConfigRow` shows a red flag and sends nothing.
- CSV partial import: groups saved before the failure remain.
- Game not found: `redirect("/dashboard")`.

## Security boundaries

- Trusts: the Next.js rewrite to the backend and the session cookie; `getGame` limits to the logged-in user's game on the server.
- Checks in the UI (comfort only): `languagePattern`, `keyPattern`, `readValue`, CSV header.
- The backend must enforce ownership, key and language names, sizes and counts. Error codes seen: `invalid_key_name`, `invalid_language`, `invalid_value`, `value_too_large`, `too_many_keys`, `nothing_to_publish`, `content_too_large`, `version_live`.
- React escapes all text; no HTML is injected.

## Performance limits

Limits come from the backend errors: 5000 texts, 500 config values, 2 MB per language. `importRows` = 1000 per request (about 640 KB by the code comment). Each render recomputes missing counts per language over all texts (fine at 5000, not tuned). Only the 5 newest versions are listed until "Show all".

## How it is tested

No frontend test file exists for this module. The backend routes it calls are covered by `Ansekai/backend/tests/e2e/content.py` (and `native.py`, which also touches the routes).

## How to add / change

1. New config type: `ConfigType`, `typeOptions`, `readValue`, maybe `shownValue`; the backend must accept it.
2. New suggested language: append to `commonLanguages`.
3. New error text: add code and English message to `errors`.
4. New draft action: add to `Patch` if `save` fits, else a function using `send("<route>", ...)` with `busy` and `status`; for a confirm, extend the `asking` union and `ConfirmDialog` props.
5. Change batch or version count: `importRows`, `shownVersions`.
6. Change the header: `Content` in `page.tsx` (server, may await data).
7. Add a changelog line under Unreleased in `CHANGELOG.md` for any feature.
