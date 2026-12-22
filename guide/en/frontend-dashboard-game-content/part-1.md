# frontend-dashboard-game-content — part 1: the Content page (texts, languages, remote config)

## What this part is

Ansekai is a game backend. A "game" in Ansekai is one of your games registered on the platform. The web panel (the "dashboard", a Next.js app in `Ansekai/frontend`) has one page per feature of a game. This part is the **Content** page of a game, at the URL `/dashboard/games/<gameId>/content`.

The Content page lets a game owner edit two things without shipping a new game build:

1. **Texts**: strings with a key (for example `menu.play`) that have one value per language (`en`, `tr`, `pt-BR`...). This is localization.
2. **Config**: remote settings with a key, a type (`bool`, `int`, `float`, `string`, `json`) and a value (for example `shop.gem_price` = 100). The game reads them at start, with a fallback in code.

Edits go into a **draft**. Nothing reaches players until the owner presses **Publish**. A publish makes a numbered **version** (1, 2, 3...). One version is **live**. Players get the live version at their next start. You can also make an older version live again (rollback) or delete a version that is not live.

The folder has three files: `page.tsx` (the server page that loads the game and shows a title), `content-editor.tsx` (the whole interactive editor, a client component), and `content.module.css` (styles; it was not part of the files listed for this chunk, so only its use is noted below). The editor does not store anything itself. Every change is sent to the backend through `/api/game/content/...` routes, and the backend answers with the whole draft again. (The backend handler code is not in this module; `next.config.ts` rewrites `/api/:path*` to the backend URL. Details of validation therefore live elsewhere. Limits shown in the error texts are the only facts known here.)

## How it works from start to finish

```
browser opens /dashboard/games/<id>/content
   |
   v
page.tsx  ContentPage -> <Suspense> -> Content (server)
   |  getGame(gameId)  -> not found? redirect /dashboard
   |  renders title, ModuleSettings (if game.modules.content), subtitle
   v
<ContentEditor gameId>   (client, "use client")
   |  useEffect: GET /api/game/content?id=<gameId>  -> Draft
   v
user edits ---> send(route, body) = POST /api/game/content/<route>
                 routes: save | publish | rollback | versions/delete
                 body always has gameId + the change
                 answer = the whole Draft  -> setDraft(answer)
   on error: answer.error code -> friendly text from `errors`
```

Everything the screen shows (percent translated, missing counts, the table, the version list) is computed on every render from the `draft` state. There is no local copy of the data except the text a person is typing in one cell.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/content/page.tsx` — server page that wraps the editor

This is a React server component page. It sets the browser title, loads the game, shows the heading and subtitle, and mounts the editor. It is only used by Next.js routing (the `ContentEditor` import is used only here, confirmed by grep).

#### `metadata`
A Next.js `Metadata` object: title `Content · Ansekai`. Next.js puts it in the page head.

#### `Content({ params })` (async, private)
Takes `params`, a promise holding `gameId`. It awaits it, then calls `getGame(gameId)` from `@/lib/auth` (loads the game of the logged-in user). If there is no game it calls `redirect("/dashboard")`. Otherwise it renders:
- A title row with `<h1>Content</h1>` and, only if `game.modules.content` exists, a `ModuleSettings` component (from `../module-settings`) given `gameId`, `module="content"`, the module config, and `webSdk` (true when `game.sdks` includes `"web"`). That is the small settings control for the content module.
- A subtitle: "Texts in every language and remote config of <game name>. Players get a publish at their next start, without a new build."
- `<ContentEditor gameId={game.id} />`.
Reading the game is a server-side data fetch; no state is changed.

#### `ContentPage({ params })` (default export)
The page Next.js calls. It takes `PageProps<"/dashboard/games/[gameId]/content">` and wraps `Content` in `<Suspense fallback={null}>`, so the page shell can show while the async work runs (nothing is shown as fallback).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/content/content-editor.tsx` — the whole editor UI

A client component (`"use client"`). It imports `ConfirmDialog` and `Select` UI parts, `timeAgo` from `@/lib/format` (turns an ISO date into "3 hours ago"), the shared styles `../game.module.css` (imported as `styles`) and its own `content.module.css` (imported as `own`). Words used: "draft" = the editable copy on the server; "live" = the version players receive.

#### Type `ConfigType`
`"bool" | "int" | "float" | "string" | "json"`. The five kinds of config value.

#### Type `Draft`
What the backend returns:
- `languages`: list of language codes in the game.
- `defaultLanguage`: the fallback language.
- `liveVersion`: number of the live version (declared, but this file reads live state from `versions[].live` instead; unclear whether the backend always sets it).
- `changed`: true when the draft differs from what is live.
- `texts`: list of `{ key, values }`, `values` maps language code to text.
- `config`: list of `{ key, type, value }`.
- `versions`: list of `{ version, texts (count), config (count), createdAt, live }`.

#### Type `Patch`
The body of a `save` request, all parts optional:
- `texts`: map key -> (map language -> string, or `null` to delete that language's text) or `null` to delete the whole key.
- `config`: map key -> `{ type, value }` or `null` to delete.
- `languages`: the full new list of languages.
- `defaultLanguage`: a new default.

#### `typeOptions`
The list for the type dropdown: the five `ConfigType` names, each as its own label.

#### `languagePattern`
Regex `^[a-z]{2,3}(-[A-Za-z0-9]{2,8})*$`. Accepts `en`, `tr`, `pt-BR`, `zh-Hans`. Used when adding a language and when checking a CSV header.

#### `keyPattern`
Regex `^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$`. A key starts with a letter or digit, then letters, digits, `_`, `.`, `-`, up to 128 characters total.

#### `importRows`
`1000`. A CSV import sends rows in groups of this size. The comment says one request takes 640 KB, so a big file is split.

#### `errors`
A map from backend error codes to friendly English messages: `invalid_key_name`, `invalid_language`, `invalid_value`, `value_too_large`, `too_many_keys` (max 5000 texts and 500 config values), `nothing_to_publish`, `content_too_large` (a language over 2 MB), `version_live` (the live version can't be deleted). `send` uses it. Unknown codes give "Couldn't save that. Try again."

#### `commonLanguages`
A long list of 43 popular language codes (en, tr, de ... ur). It feeds the `<datalist>` hints of the "add language" box. The box also accepts any other code that fits `languagePattern`.

#### `shownVersions`
`5`. Only the five newest versions show until the user presses "Show all".

#### `configIdeas`
Four starter config values shown on an empty config tab: `event.winter` (bool false), `shop.gem_price` (int 100), `match.round_seconds` (float 90), `news.message` (string ""). One click saves one.

#### `languageName(code)`
Returns the English name of a language using `Intl.DisplayNames`. If the browser does not know the code or throws, it returns the code itself. Example: `languageName("tr")` gives "Turkish". Pure, no side effects. Used in the language chips, the datalist and table headers.

#### `parseCsv(text)`
A small CSV reader that returns rows of cells. It understands spreadsheet-style quotes: a cell in `"..."` may hold commas and new lines, and `""` inside quotes means one quote. Row ends are `\n`, `\r` or `\r\n`. After the loop it flushes the last cell/row if there is leftover. At the end it drops rows where every cell is empty. Only `,` is a separator (no semicolons). Example: `key,en,tr\nmenu.play,Play,Oyna` gives two rows of three cells. Called by `importCsv`.

#### `csvCell(value)`
Writes one cell for output: if the text has a quote, comma or line break, it wraps it in quotes and doubles inner quotes. Otherwise it returns it as is. Used by `exportCsv` and `sampleCsv`.

#### `shownValue(type, value)`
What to show in a config input: for `string` the plain string, for others `JSON.stringify(value)` (so `true`, `100`, `{"a":1}`).

#### `readValue(type, text)`
The reverse: turns typed text into a typed value, or `undefined` if it does not fit.
- `string`: the text as is (always valid).
- `bool`: only exactly `"true"` or `"false"`.
- `int`: must match `^-?\d+$` after trim, then `Number`.
- `float`: not empty after trim and `Number` must be finite.
- `json`: `JSON.parse`, `undefined` on error.
Note: a JSON value that is literally `undefined` cannot exist, so `undefined` safely means "bad".

#### `TextCell({ value, missing, label, onSave })`
One editable text box (textarea) for one key in one language. It keeps what you type in local state starting from `value`. On blur, if the text changed from `value`, it calls `onSave(text)`. A missing text gets an extra CSS class and the placeholder "Missing". Its parent gives it a `key` equal to the current server text, so when the server value changes, React recreates the cell and it starts again from the new value (the comment says this). Edge case: if a save fails, the box keeps the typed text (the parent re-renders with the old value but the key is the same, so the cell is not reset).

#### `ConfigRow({ item, onSave, onDelete })`
One row of the config list: key name, a type dropdown, a value editor, a delete button.
- State: `text` (typed value, starts from `shownValue`) and `wrong` (red flag).
- Inner `save(type, typed)`: runs `readValue`; sets `wrong` if it is `undefined`. If valid and different from what is stored (type or value changed, compared by JSON text), it awaits `onSave(type, value)` and sets `wrong` when the save failed. No change means no request.
- Changing the dropdown calls `save(newType, text)` using the current text, so changing type to `int` while the text is `abc` marks the field wrong and sends nothing.
- A `bool` item shows two toggle buttons, `true` and `false` (inside a `segmented` group, `aria-pressed` set when `text` equals it); pressing one saves at once. Other types show an input that saves on blur.
- The delete button (an X icon) calls `onDelete`.
The parent gives a key made of key, type and value, so a server change recreates the row.

#### `ContentEditor({ gameId })` (exported)
The main component. Only `page.tsx` uses it.

State it holds: `draft` (null until loaded), `failed`, `tab` (`texts` or `config`), `filter` (search text), `newKey`, `newLanguage`, `problem` (error text), `busy` (a long action is running), `asking` (which confirm dialog is open: publish, or rollback/delete with a version), `chosen` (language being translated), `everyLanguage` (show all language columns), `onlyMissing`, `allVersions`, `status` (success text), and a ref `file` to the hidden file input.

**Loading effect.** On mount and whenever `gameId` changes it does `GET /api/game/content?id=<gameId>` with an `AbortController`. A non-OK response throws; on success `setDraft`. Errors other than abort set `failed`. The cleanup aborts the request. While `draft` is null the component renders nothing, or "Couldn't load the content. Try again." if `failed` (there is no retry button; reload the page).

**`send(route, body)` (private).** Clears `problem`, then `POST /api/game/content/<route>` with JSON `{ gameId, ...body }`. It parses the answer (null if not JSON). If the response is not OK or empty, it sets `problem` from `errors[answer.error]` or the generic message and returns false. On success it replaces the draft with the answer and returns true. Network errors give the generic message and false. Every change in the page goes through it. Routes used: `save`, `publish`, `rollback`, `versions/delete`.

**`save(patch)`.** Shortcut for `send("save", patch)`.

**`addKey()`.** Trims `newKey`, checks `keyPattern` (else shows the invalid key message). On the texts tab it saves `{ texts: { [key]: {} } }` (an empty text entry with no languages). On the config tab it saves a `string` value `""`. On success it clears the input. Called by the "Add key" form submit.

**`addLanguage()`.** Trims `newLanguage`, needs a loaded draft and a match with `languagePattern` (else invalid language message). Saves `{ languages: [...draft.languages, language] }`. Clears the input on success. Note: it does not check for duplicates here (unclear: whether the backend rejects a language already present).

**`importCsv(picked)`.** Reads a chosen CSV file.
1. `parseCsv` the file; the first row is the header `key,en,tr...`; languages are the header cells from the second on, trimmed.
2. If there is no header, fewer than 2 columns or any language fails `languagePattern`, shows "The first row should be key and then the languages, like key,en,tr." and stops.
3. Sets `busy`, finds `added` languages (in the file but not in the game).
4. Loops over the data rows in groups of `importRows` (1000). For each row it builds a map language -> text, skipping empty cells (so an empty cell keeps the text that is there; an import never deletes). The key is the first cell trimmed. Rows are placed into a `texts` patch (a repeated key in the same group overwrites the earlier row).
5. Sends `save({ texts, languages? })`. The new language list is only sent in the first group (`start === 0`), as `[...draft.languages, ...added]`.
6. Stops at the first failed group. `saved` counts keys sent in successful groups.
7. Status: "Imported N text(s)." or empty; `busy` false.
Side effects: several POSTs, one per group. An invalid key inside the CSV is rejected by the backend (the whole group fails then, with the error shown); a partial import is possible when a later group fails (earlier ones stay saved). A header value uses `draft` captured at the start, which is fine because languages are only added in group 0.

**`exportCsv()`.** Builds a CSV from the draft: header `key` plus all languages, one row per text, missing values as empty. Creates a Blob, a temporary link with `download="texts.csv"`, clicks it, then revokes the object URL. Runs only in the browser.

**`sampleCsv()`.** Same idea, filename `texts-sample.csv`, with the game's languages as columns and two example rows: `menu.play` = "Play" and `shop.buy` = "Buy for {price}" in the default language, empty elsewhere. Shown on the empty-texts screen as "Download a sample". The `{price}` shows that placeholders are just part of the text (what the game does with them is not in this file).

**`publish()`.** Sets `busy`, clears status, `send("publish", {})`. On success status is "Published, players get it at their next start." Then `busy` false and the dialog closes.

**`rollback(version)`.** `send("rollback", { version })`; status "Version N is live again." The dialog text explains the draft keeps newest edits.

**`deleteVersion(version)`.** `send("versions/delete", { version })`; status "Version N is deleted." The backend refuses the live one (`version_live`); the UI also hides the delete button on the live version.

**Derived values computed on each render (after the `if (!draft)` early return).**
- `fallback` = default language; `others` = other languages.
- `missingIn(language)` = number of texts whose value for that language is empty/absent.
- `done(language)` = percent translated, 100 when there are no texts.
- `target` = the language being translated: `chosen` if still in `others`, else the one with the most missing (`toSorted` by missing descending), else `""`.
- `columns` = all languages when `everyLanguage`, else `[fallback, target]`.
- `search` = lowercased trimmed filter. `texts` = rows passing the "Only missing" filter (some shown column is empty) and the search (key or any value contains it). `config` = items whose key matches.
- `live` = the live version object; `versions` = all or the first five.

**What it renders.** Three cards and an optional dialog.
1. *Publish card*: heading "Version N is live" or "Nothing is live yet"; the Publish button is disabled while busy, or when there are no changes and something is live. A hint tells whether the draft has unpublished changes. The version list shows number, counts of texts and config, time ago, and either a "Live" tag or "Make live" and a trash button. A "Show all N versions" toggle appears over five versions. A `role="status"` span shows `status`.
2. *Languages card*: title with count; a form with a text input plus datalist of common languages not yet added (with English names) and an Add button (disabled while empty). A hint explains fallback: a player gets its own language, then the language it is a dialect of, then the default. A chip group: the default language (not clickable) and a button per other language showing its percent (class `complete` at 100). Clicking one sets `chosen` and turns off `everyLanguage`. Under it, when a target exists and "Every language at once" is off, a bar shows how many texts are missing, with "Make default" (saves `defaultLanguage`) and "Remove" (saves the list without it).
3. *Entries card*: a hidden file input (accepts .csv; the handler clears the input value so the same file can be picked again, then calls `importCsv`); a toolbar with the Texts/Config switch with counts, a search box (only when that tab has items), Import/Export CSV buttons (texts tab with items); the filter checkboxes "Only missing" and "Every language at once" (the second only when more than one non-default language). The texts tab renders a table: Key column, one column per language in `columns` with `TextCell`s, and a delete X. Saving an empty text sends `null` for that language (deletes it). The delete X sends `null` for the whole key. The config tab renders a `ConfigRow` list. Empty states: a texts empty card (Import CSV and Download a sample) and a config empty card with `configIdeas` buttons. A "Nothing matches" hint shows on the texts tab when the filter hides every row (the config tab has no such hint). The search box filters both tabs by the same `filter` text. Finally the "New key" form, and the `problem` text.
4. *ConfirmDialog* when `asking` is set; its title, text and button differ for publish, rollback and delete; `pending` is `busy`; closing clears `asking`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `languagePattern` | `^[a-z]{2,3}(-[A-Za-z0-9]{2,8})*$` | Valid language code |
| `keyPattern` | `^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$` | Valid key, up to 128 chars |
| `importRows` | 1000 | Rows per import request |
| `shownVersions` | 5 | Versions visible before "Show all" |
| `commonLanguages` | 43 codes | Suggestions in the add-language box |
| `configIdeas` | 4 items | One-click starter config values |
| Max texts / config (from `errors`) | 5000 / 500 | Backend limit, `too_many_keys` |
| Max size per language (from `errors`) | 2 MB | Backend limit, `content_too_large` |
| API routes | GET `/api/game/content?id=`, POST `/api/game/content/{save,publish,rollback,versions/delete}` | Backend calls (rewritten to the backend by `next.config.ts`) |

## Things that bite

- The server answer to every POST is the whole draft. `setDraft(answer)` replaces everything, so never keep stale copies of draft data in other state.
- `TextCell` and `ConfigRow` rely on React `key` to reset from the server. The `TextCell` key is the current server value of that cell; do not change it, or edits would be lost or stale text would stay.
- An empty text typed in a cell means delete that language's text (`null`), not "set to empty".
- CSV import never deletes: empty cells are skipped. Keys in the CSV are only trimmed, not validated here (a row with an empty first cell is sent with the key `""`, which the backend should reject); the backend validates. A failed middle group leaves a partial import.
- The CSV parser supports only commas. A semicolon CSV (some spreadsheet locales) will fail the header check.
- `importCsv` uses `draft` captured when it starts. New languages are sent only with the first group.
- The Publish button is disabled when nothing changed and something is live; when nothing is live it stays enabled, though the backend can answer `nothing_to_publish`.
- Deleting a version is final and its number is not reused (dialog text). The live version cannot be deleted.
- Rolling back keeps the draft; the draft is not reset to that version.
- Error texts are English only, on purpose (per the project's habit); unknown codes get a generic message.
- `liveVersion` is declared in `Draft` but the UI never reads it.
- Everything here only checks input for convenience. The real validation and limits are on the backend; do not trust the UI patterns as security.

## How to change it

1. **Add a new config type** (for example `"color"`): add it to `ConfigType`, to `typeOptions`, and add a branch in `readValue` and (if it needs special display) `shownValue` in `content-editor.tsx`. The backend must accept the type too (not in this module).
2. **Add a new suggested language**: append its code to `commonLanguages`. It will show in the datalist with its English name from `languageName`.
3. **Add a new error message**: add the backend error code and the English text to the `errors` map; `send` picks it up automatically.
4. **Add a new action that changes the draft** (for example "duplicate key"): add a field to `Patch` if it fits `save`, or write a new function that calls `send("<new route>", {...})` like `rollback` does, set `busy` and `status` the same way, and wire a button. If it needs confirmation, extend the `asking` union and the `ConfirmDialog` props at the bottom.
5. **Change how many versions show or the import batch size**: edit `shownVersions` or `importRows` (keep the batch under the backend request size limit).
6. **Add info to the page header**: edit `Content` in `page.tsx`; it runs on the server, so it can await server data before rendering.
