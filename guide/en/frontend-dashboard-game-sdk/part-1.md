# frontend-dashboard-game-sdk — part 1: the SDK tab of a game

## What this part is

Ansekai is a game backend: accounts, data, rooms, plugins and files for games. The dashboard is its Next.js website where a developer manages a game. This part is the **SDK tab** of one game, at the route `/dashboard/games/[gameId]/sdk`. It is linked from the game menu (`game-menu.tsx`, entry labelled "SDK").

The tab does two things. First, it shows the game key and ready-to-copy code snippets for each client library (Web, Native C/C++, Unity, Godot) plus a raw-HTTP or "open a session" snippet, with the game's real key filled in. Second, it lets the developer switch each SDK on or off for the game. An SDK that is off is refused by the server with the error `sdk_off`.

Two files: `page.tsx` is a server component (it runs on the server, reads the game, builds the text). `sdk-picker.tsx` is a client component (it runs in the browser, holds the toggle state and saves it).

Words used here: **module** = one feature area of a game (e.g. auth) with its own settings. **Game key** (`game.apiKey`) = the secret-ish string a client sends to say which game it belongs to. **Link / session** = the sealed connection used when a module runs on TCP, UDP or WebTransport instead of plain HTTPS. **Quantum** here means the key exchange is not plain TLS (post-quantum, ML-KEM).

## How it works from start to finish

```
browser opens /dashboard/games/<id>/sdk
  -> SdkPage (sync, wraps in Suspense)
     -> Sdk (async server component)
        -> await params, getGame(gameId)  (lib/auth.ts)
        -> no game? redirect("/dashboard")
        -> read game.modules.auth.{mode,keyExchange}
        -> build snippet strings with game.apiKey
        -> render cards; <SdkPicker gameId sdks> inside
browser: user clicks a switch
  -> SdkPicker.toggle(id)
     -> update local state at once (optimistic)
     -> POST /api/game/sdks {gameId, sdks:[...]}
        ok  -> router.refresh() (server re-renders page, Unity/Godot hints update)
        bad -> roll back state, show "Couldn't save that."
```

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/sdk/page.tsx` — server page that shows the key and the snippets

Imports `getGame` from `@/lib/auth`, the shared stylesheet `../game.module.css` (this part has no CSS file of its own; classes used are `title`, `subtitle`, `card`, `hint`, `key`, `snippet`), and `SdkPicker`.

#### `metadata`
Next.js page metadata. Sets the browser tab title to "SDK · Ansekai".

#### `Sdk({ params })` (async, private)
Takes `params`, a Promise of `{ gameId }` (this Next.js version hands params as a promise, so it is awaited). Calls `getGame(gameId)`. If it returns nothing (game missing or not the user's), it calls `redirect("/dashboard")`. Side effects: one data fetch inside `getGame`; the rest is pure string building. Called only by `SdkPage`.

Values it derives:
- `mode`, `keyExchange` from `game.modules.auth`.
- `quantum = keyExchange !== "tls"`: true when the key exchange is the post-quantum one.
- `overTls = mode === "http" || mode === "websocket"`: true when the auth module's connection is already carried by TLS, so a plain HTTP call is enough.

Snippet strings (template literals; `${game.apiKey}` is the real key, so the page shows secrets only to a logged-in owner):
- `login`: a `curl` POST to `https://ansekai.dev/api/players/login` with headers `Content-Type` and `X-Ansekai-Key`, and a sample email/password body. Shown when `overTls`.
- `web`: Web SDK (`@ansekai/web`). `createClient({url, gameKey})`, then `auth.guest()` if `game.authMethods.guest` is on, else `auth.login(...)`. Then `data.set/get`, `realtime.subscribe("config/version", ...)`, `plugins.call("buySword")`, `storage.upload(file, {name, access:"public"})`.
- `native`: C code using `ansekai_options_init`, `ansekai_create`, `ansekai_guest` or `ansekai_login`, `ansekai_call("data.set", json)`, `ansekai_upload_file`, a loop calling `ansekai_poll` (callbacks run on the game's own thread), and `ansekai_destroy`. `options.storage_path` keeps the session between runs. Backslashes are doubled in the template so the output has `\n` and `\"`.
- `unity`: C# `MonoBehaviour` using `AnsekaiBehaviour`, `client.auth.guest_async()` or `login_async(...)`, `data.set_async`, `rooms.match_async("duel")`. Method names are snake_case on purpose (project style).
- `godot`: GDScript using an `AnsekaiClient` node, `guest()` or `login(...)` then `.done`, `request("data.set", ...)`, `find_match("duel")`. Indented with tabs.
- `link`: a `curl` POST to `https://ansekai.dev:4443/api/link/session` (the session-opening call for TCP/UDP/WebTransport modules). Body is `{"publicKey":"<ML-KEM public key as hex>"}` when `quantum`, else `{}`. Port 4443 is hard-coded.

Rendered cards, in order:
1. **Game key**: `game.apiKey` in a `<code>`.
2. `SdkPicker` with `game.id` and `game.sdks`.
3. **Web SDK**: install by `npm install @ansekai/web`, or from jsDelivr, unpkg or esm.sh. Says every client starts on HTTP and moves to the module's connection by itself.
4. **Native SDK**: repo `github.com/ansekaihq/Ansekai-Native`, CMake, Windows/macOS/Linux/Android/iOS, all connection kinds, post-quantum TLS.
5. **Unity**: if `game.sdks` contains `"unity"` or `"unity-webgl"`, shows install text (Package Manager, git URL `github.com/ansekaihq/Ansekai-Unity.git#upm/v1.5.0`, Unity 2021.3+) and, per missing one, a warning ("Unity is off ... refused outside WebGL", "Unity WebGL is off ..."). If both are off, says both are off. The version `v1.5.0` is hard-coded in the text and must be updated by hand on a new Unity release.
6. **Godot**: if `game.sdks` contains `"godot"`, shows install text (Godot 4.5+, AssetLib or `addons/ansekai` from `github.com/ansekaihq/Ansekai-Godot`); otherwise says Godot is off.
7. Last card: title "Any other game" and the `login` curl when `overTls`; title "Open a session" and the `link` curl otherwise. The hint says Unreal comes next; for non-TLS modes it names the port with `mode.toUpperCase()` and, if `quantum`, tells how to open the ciphertext with the private key and join it with HKDF-SHA256.

Edge cases: a game with no `sdks` entries just shows all as off; the Web and Native cards are always shown even if those SDKs are off.

#### `SdkPage({ params })` (default export)
The real page component. Not async. Wraps `<Sdk>` in `<Suspense fallback={null}>` (so nothing is drawn until data is ready). `params` is typed with the generated `PageProps<"/dashboard/games/[gameId]/sdk">`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/sdk/sdk-picker.tsx` — client component with the on/off switches

Marked `"use client"`. Uses `useRouter` and `useState`, and the shared `../game.module.css` (classes `card`, `hint`, `sdkList`, `row`, `toggle`, `sdkSoon`, `accessTag`, `error`).

#### `engines` (constant)
List of engines that are not ready: one entry, `unreal`, label "Unreal", text "C++ and Blueprints.", state "Coming soon". Shown as a row with a tag instead of a switch.

#### `kinds` (constant)
The SDKs that can be switched. Each has `id`, `label`, `on` text and `off` text (shown under the label as small text):
- `web` "Web SDK": on = HTTP stays open in every module because the Web SDK starts there; a module set to "Only this connection" still takes HTTP. Off = such a module refuses HTTP too.
- `native` "Native SDK": on = C/C++ games on the five platforms; follows each module's connection from its first answer. Off = changes no module setting.
- `godot` "Godot": plugin for Godot 4.5+ (GDScript and C#). Off = every call refused with `sdk_off`. The text explains the plugin names itself in each call, so this blocks it by mistake-proofing, not security: the game key is what really lets a client in.
- `unity` "Unity": package for Unity 2021.3+. Same off rule as Godot.
- `unity-webgl` "Unity WebGL": browser builds of Unity; they start on HTTP, so HTTP stays open in every module. Off = WebGL calls refused with `sdk_off`, other Unity platforms continue.

The ids are the strings stored in `game.sdks` and checked by `page.tsx` (`"unity"`, `"unity-webgl"`, `"godot"`). Server-side enforcement lives in the backend (not in this part).

#### `SdkPicker({ gameId, sdks })` (exported)
Props: the game id and the list of enabled SDK ids. State: `chosen` (starts as `sdks`) and `failed` (bool). Renders a card titled "SDKs", a row per entry of `kinds` (label, on/off text, a `role="switch"` button with `aria-checked` and `aria-label`), then a row per entry of `engines`, then the error line "Couldn't save that. Try again." if `failed`.

Note: `chosen` is initialised once from props; after `router.refresh()` the prop changes but the state is kept (it already matches).

#### `toggle(id)` (async, inner function)
Called by the switch's `onClick` (with `void`). Steps: remember `before = chosen`; compute `next` (remove `id` if present, else append); set state to `next` at once and clear `failed`; `fetch("/api/game/sdks", POST, JSON {gameId, sdks: next})`. If the response is not ok, it throws `Saving failed with <status>`. On success calls `router.refresh()` so the server page re-renders. On any error, state goes back to `before` and `failed` becomes true. It sends the whole list, not a single change. Two quick clicks can race (each computes from the state it saw; the later request wins on the server, and a failure rolls back to its own `before`). The API route itself is in another module (unclear: its checks are not read here).

Callers: `page.tsx` renders `SdkPicker` once.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| route | `/dashboard/games/[gameId]/sdk` | the tab |
| save endpoint | `POST /api/game/sdks` body `{gameId, sdks}` | stores enabled SDK ids |
| SDK ids | `web`, `native`, `godot`, `unity`, `unity-webgl` | values in `game.sdks` |
| `engines` | `unreal` (coming soon) | not switchable |
| redirect target | `/dashboard` | when the game is not found |
| session URL | `https://ansekai.dev:4443/api/link/session` | in the `link` snippet |
| login URL | `https://ansekai.dev/api/players/login` | in the `login` snippet |
| header | `X-Ansekai-Key` | carries the game key |
| Unity package ref | `upm/v1.5.0` | hard-coded in the hint text |
| `quantum` | `keyExchange !== "tls"` | picks the link body |
| `overTls` | mode is `http` or `websocket` | picks login vs link snippet |
| error code | `sdk_off` | what a refused SDK gets |

## Things that bite

- The key is printed in the page HTML. It is only for the logged-in owner; never move this code to a public page.
- Host names and ports (`ansekai.dev`, `4443`) are hard-coded, not read from settings. A self-hosted install would show wrong URLs.
- The Unity version `v1.5.0` is typed in text; it will go stale.
- SDK ids in `kinds`, in `page.tsx` checks and in the backend must match exactly; a typo silently shows "off".
- The Web and Native cards do not check `game.sdks`; only Unity and Godot cards do.
- Snippets are plain strings: editing them means keeping the escaping (`\\` for line breaks in curl, `\\n` and `\\"` in the C code, and `${...}` for live values).
- `toggle` is optimistic; on failure the user only sees the generic error text.
- Params are a Promise in this Next.js version (see `frontend/AGENTS.md`): always `await params`.

## How to change it

1. **Add a new SDK switch (e.g. "Unreal" when ready):** in `sdk-picker.tsx` move the entry from `engines` to `kinds` with `id`, `label`, `on`, `off`. Add its id to the backend's allowed list (other module). In `page.tsx` add a snippet constant and a `<section className={styles.card}>`, and gate its hint on `game.sdks.includes("<id>")` like Godot.
2. **Change a snippet:** edit the matching template string (`web`, `native`, `unity`, `godot`, `login`, `link`) in `Sdk` in `page.tsx`; keep `${game.apiKey}` and the guest/login ternary.
3. **Bump the Unity package version:** edit the `upm/v1.5.0` text inside the Unity hint in `page.tsx`.
4. **Change the on/off explanations:** edit the `on`/`off` strings in `kinds` in `sdk-picker.tsx`.
5. **Add a new connection mode to the last card:** adjust `overTls`/`quantum` and the hint text in `Sdk`; add a snippet and choose it in the final `<pre>`.
