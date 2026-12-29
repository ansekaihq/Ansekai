# components/site: architecture

Scope: the 24 `.tsx`/`.ts` files and their CSS modules in `Ansekai/frontend/src/components/site`. Details per symbol: [part-1](../../../../guide/en/frontend-components-site/part-1.md), [part-2](../../../../guide/en/frontend-components-site/part-2.md). Index: [README](../../../../guide/en/frontend-components-site/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Short glossary. Ansekai = the game backend this site sells. Main = the central server with the database and admin; node = an extra regional server. Room = a live match. Kumi = visual node-graph scripting. Rewind = the room's lag compensation. Wasm = WebAssembly. "Client component" = has `"use client"`, runs in the browser.

## Parts and how they talk

The module has no shared state and no central controller. Each widget is independent. They are grouped by what they need.

- Static display (no effects): `engine-strip`, `game-marquee`, `stories`, `save-slots`, `kumi-preview`, `lost-page`, `faq` (client, only open state), `code-tabs`, `kumi-tour`, `gauge`, `pricing-plans` (client, interval switch).
- Canvas or WebGL scenes: `connection-lanes` and `rewind-shot` (2D canvas, own loop), `physics-2d` (Box2D wasm), `physics-3d` (three.js + Jolt wasm), `world-layers` (three.js).
- A picture and its video: `hero-scene`, one of the scenes of `src/lib/hero.ts` behind the headline. The section around it has no menu of a right click, a browser would offer the one of the video there.
- Fetching widgets: `network-status` (`/api/site/status`, `useRegions`), `server-browser` (`useRegions`), `stat-strip` (`/api/site/numbers`), `use-language` (`/api/site`) and `missing-page`, the 404 page that uses it.
- Server component: `start-link` (reads the session with `getCurrentUser`).
- Pairs: `kumi-tour` wraps `kumi-preview` and drives it with the `data-kumi-step` attribute; `physics-2d` and `physics-3d` share `physics-scenes.module.css`.

Callers: `src/app/page.tsx` uses all widgets except `MissingPage`, `LostPage` and the hooks; `app/not-found.tsx` uses `MissingPage`, `app/error.tsx` and `app/global-error.tsx` use `LostPage`; `error.tsx`, `global-error.tsx` and `components/legal/cookie-notice.tsx` use `useWords`.

## Main data flows

Props flow (most widgets):

```
admin panel -> backend -> /api/site (LandingContent) -> page.tsx (server) -> props -> widget -> DOM / canvas
src/lib/site-data.ts (codeSamples) -> page.tsx -> CodeTabs
```

The scene behind the headline:

```
admin side -> backend -> /api/site (hero) -> page.tsx: heroScenes(hero, language)
   section of the hero:  <style> heroStyle(scenes)     colors and the picture that go with data-hero
                         <script> heroPick(scenes)     before anything is drawn: picks the scene, writes data-hero, preloads its picture
                         <HeroScene scenes>            every picture hidden and lazy but the one that is on
   after hydration:      HeroScene reads data-hero -> <video> of that scene -> onPlaying -> shown over its picture
```

Heavy scene (physics-2d, physics-3d, world-layers):

```
mount -> IntersectionObserver (rootMargin 400px)
   near screen -> dynamic import (box2d3-wasm / three + Jolt) + pictures or glb models
   loaded -> run(): build world -> requestAnimationFrame loop
   off screen -> loop pauses     unmount -> cancel frame, disconnect observers, free GPU / wasm objects
```

Live numbers:

```
StatStrip   -> fetch /api/site/numbers (no-store) -> compact(value, language)
NetworkStatus -> fetch /api/site/status (no-store) + useRegions() -> ping bars + day strip
ServerBrowser -> useRegions() -> /api/site/regions, then ping <probe>/api/network/ping from the browser
useSite     -> English first, no docs -> fetch /api/site -> { words, docsUrl }; useWords is its words
StartLink   -> Suspense -> Resolved -> getCurrentUser() -> /dashboard or /login
```

## State and where it lives

- Memory only (React state, refs, canvas, GPU, wasm memory). Examples: `faq` open index, `pricing-plans` interval (default `"month"`), `code-tabs` active tab, loaded data of the fetching widgets.
- Database: none here. The numbers, status, regions and words come from the backend, which keeps them in its own database.
- Files: static assets under `public/` (the pictures and videos of the scenes under `public/landing/hero/`, tavern `.glb` models under `public/models/tavern/`, the race track, killcam pictures). The files of a scene that an admin added come from `/api/site/hero?id=`. Nothing is written.
- Session storage: `hero`, the id of the last scene in this tab, written by the script of `heroPick`.
- Cookies: none set here; `StartLink` only reads the session on the server.

## Threads and locks

Everything runs on the browser main thread. There are no locks. Concurrency is only async: dynamic imports, `fetch`, `requestAnimationFrame`, and observers. Wasm engines (Box2D, Jolt) are called synchronously from the frame loop with a fixed step (1/60 s) and an accumulator capped at 0.1 s per frame. A late async result must not touch an unmounted widget: effects use cancel flags, an `AbortController` (`useSite`) and cleanup functions.

## How it fails and recovers

- Fetch errors (status, numbers, regions, site language): widgets keep their default (empty or English) and do not retry. `useWords` stays English.
- Scene load errors (wasm, models, pictures): mostly silent (`.catch(() => {})` or no catch); an empty frame stays and the page still works. A video that doesn't start leaves the picture of its scene.
- Missing WebGL or no wasm: the scene does not appear (unclear: the exact fallback per scene, see the parts).
- `prefers-reduced-motion`: scenes draw one still picture, `hero-scene` keeps its picture and loads no video.
- Recovery is a page reload. There is no supervisor.
- Leaks are the main risk: wasm objects (`jolt.destroy`, Box2D `.delete()`) and three.js GPU objects must be freed on cleanup.

## Security boundaries

- The widgets run in the visitor's browser and trust only what the backend returns. They use no secrets.
- Text from the admin (`LandingContent`) is rendered by React as text, so it is escaped. No widget of this folder uses `dangerouslySetInnerHTML`.
- `server-browser` and `network-status` ping `probe` URLs given by the backend through `useRegions`; the page does not validate them further.
- `start-link` decides the button only; real access control is in the dashboard routes and `src/proxy.ts`, not here.
- `pricing-plans` shows prices from Paddle offers, but the real charge is decided at checkout by the backend.

## Performance limits

- Caps: device pixel ratio 2 on canvases, 1.75 on physics-3d and world-layers; the pack of the race track is about 200 KB.
- `hero-scene`: one picture and one video of a visit are loaded, never those of another scene. No video at all with reduced motion or when the browser saves data. It pauses out of sight.
- physics-3d keeps at most `maxLoot` = 70 pieces and drops one every `dropEvery` = 0.28 s.
- Heavy libraries are loaded with dynamic `import()` only when the card is near the screen (400px margin).
- Off-screen scenes stop their frame loop.
- Fetching widgets fetch once per mount, so many `useWords` users fetch many times.

## How it is tested

No test file covers this folder. What `npm test` runs is about `src/lib` (Kumi, and the texts and the interval of the plans that `pricing-plans` shows), not about these widgets. Checks are visual: run the frontend and look at the landing page (including reduced motion and a narrow phone width). Typing and lint run through `tsc` and `eslint` of the frontend.

## How to add / change

- New widget: create `name.tsx` (plus `name.module.css`), add `"use client"` only if it needs state, effects or browser APIs, then import it in `src/app/page.tsx` and pass text through `LandingContent` and `src/lib/i18n` so en/tr stay in sync.
- New animated scene: copy the pattern of `rewind-shot`: `ResizeObserver`, `IntersectionObserver`, reduced-motion still frame, cleanup of frame and observers. Free every wasm or GPU object.
- New code tab: add `{ label, code }` to `codeSamples` in `src/lib/site-data.ts`.
- New connection mode: add it to the `modes` the page passes to `ConnectionLanes` (`name`, `text`, `browsers`, `lost`); `"HTTP"` and `"drops"` are matched by exact string.
- New tavern model: add the `.glb` under `public/models/tavern/`, add its key to `models`, add a row in `props` in `run`.
- New scene behind the headline that comes with the site: files in `public/landing/hero/` and an entry in `builtIn` of `src/lib/hero.ts`, see [lib](../../lib/ARCHITECTURE.md). An admin adds others without a change of the code.
- New Kumi picture detail: edit `cards` and `wires` in `kumi-preview.tsx`; keep tour points and `data-kumi-step` CSS rules in sync.
- New error-page way: push a `Way` into the `ways` of the page; a new icon goes in `Icon` and `paths` of `lost-page.tsx`.
- New stat: `Labels` and `Numbers` in `stat-strip.tsx`, a row in `StatStrip`, the backend `/api/site/numbers` route and the landing content.
- Pricing: `pricing-plans` gets ready cards, the cheapest first. `columnsFor` in `lib/plans` says how many stand in a row, for two to eight of them.
- Add a CHANGELOG.md line under Unreleased for every feature.
