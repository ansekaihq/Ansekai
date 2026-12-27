# frontend-components-site — part 2: the landing page's scenes, pricing, stats and small helpers

## What this part is

Ansekai is a game backend (accounts, rooms, files, plugins and more). Its public landing page is a Next.js (React) page at `Ansekai/frontend/src/app/page.tsx`. The folder `Ansekai/frontend/src/components/site` holds the building blocks of that page. This part covers ten files from that folder, in alphabetical order: a 3D tavern scene (`physics-3d.tsx`), the pricing cards (`pricing-plans.tsx`), a killcam canvas animation (`rewind-shot.tsx`), a "load screen" of save slots (`save-slots.tsx`), a server list that pings real regions (`server-browser.tsx`), the "start" button (`start-link.tsx`), the numbers strip (`stat-strip.tsx`), the customer quotes (`stories.tsx`), a language hook (`use-language.ts`) and a race track shown as players see it and as the shapes a room checks (`world-layers.tsx`).

Words used here. "Region" = a place where Ansekai nodes run (for example Frankfurt). "Main" = the central Ansekai server that owns the database and the admin; a "node" = an extra server in a region. "Room" = a live match session players join. "Rewind" = the room's lag compensation: when a shot arrives, the room looks back in time by the player's ping to check the hit against where the target was. "Paddle" = the payment provider that sells the plans. "Jolt" = the Jolt Physics engine, here built to WebAssembly so it runs in the browser. "Three" = three.js, a 3D library. The "admin" is the owner of the site, who writes the landing words in the admin panel (they arrive as `LandingContent`).

Most files are pure display. Only a few talk to the server: `stat-strip.tsx` calls `/api/site/numbers`, `use-language.ts` calls `/api/site`, `server-browser.tsx` uses the shared `useRegions` hook (in `@/lib/use-regions`, outside this part) that calls `/api/site/regions` and pings each region's `/api/network/ping`, and `start-link.tsx` reads the session on the server. The two big scene files (`physics-3d.tsx`, `rewind-shot.tsx`) never touch the network except to load their pictures and models.

## How it works from start to finish

`app/page.tsx` is the only caller of all components here except the hooks: `useWords` is used by `app/error.tsx`, `app/global-error.tsx` and `components/legal/cookie-notice.tsx`, `useSite` by the 404 page (`missing-page.tsx`, part 1).

```
page.tsx (server component, static page)
 |- StartLink (nav + closing)  -> Suspense -> Resolved -> getCurrentUser() -> /dashboard or /login
 |- StatStrip                  -> browser fetch /api/site/numbers -> compact numbers
 |- ServerBrowser              -> useRegions() -> list + ping per region
 |- RewindShot                 -> canvas, own requestAnimationFrame loop, 6.4 s round
 |- Physics3d                  -> when near screen: load three + Jolt + 13 glb models -> run()
 |- WorldLayers                -> when near screen: load three + one glb pack -> run(), a round of ten seconds
 |- SaveSlots                  -> static SVG cards from admin words
 |- Stories                    -> static quote list
 '- PricingPlans               -> admin words + Paddle offers, month/year toggle

error pages / cookie notice -> useWords() -> fetch /api/site -> dictionary of the site language
404 page                    -> useSite()  -> fetch /api/site -> dictionary and address of the docs
```

The two animated scenes share one pattern: a `ResizeObserver` keeps the size right, an `IntersectionObserver` stops drawing when the card is off screen, and `prefers-reduced-motion: reduce` makes them draw one still picture instead of animating. The cleanup function returned from `useEffect` cancels the frame and disconnects the observers.

## Files

### `Ansekai/frontend/src/components/site/physics-3d.tsx` — a 3D pirate tavern where coins and gems fall into a chest, using real Jolt physics

A client component (`"use client"`). It shows what the physics feature of Ansekai looks like: loot falls into an open chest, collides, bounces and piles up. It is all done in the visitor's browser. It imports three.js and Jolt only as types at the top; the real libraries are loaded later with dynamic `import()` so they cost nothing until the card is near the screen. Styles come from `physics-scenes.module.css` (classes `scene` and `tavern`).

#### types `Three`, `Jolt`, `Post`, `Kit`
`Three` and `Jolt` are the module types of three.js and Jolt. `Post` names the four post-processing classes (EffectComposer, RenderPass, UnrealBloomPass, OutputPass) used for the glow. `Kit` bundles `{ three, jolt, post }` so `run` gets everything in one argument.

#### constants `step`, `dropEvery`, `maxLoot`, `fadeTime`
`step` = 1/60 second, the fixed physics tick. `dropEvery` = 0.28 s between new pieces of loot. `maxLoot` = 70, how many pieces may stay before the oldest starts to shrink away. `fadeTime` = 0.4 s, how long that shrinking takes.

#### constant `models` and type `Models`
A map from a short name to the path of a `.glb` 3D model under `/models/tavern/` (barrel, bottles, chest, coins, counter, three gems, lute, bottle, stool, table, shelves). The comment says they are CC0 (Quaternius Pirate Kit and Sushi Restaurant Kit). `Models` is the same keys mapped to loaded three.js objects. `as const` keeps the key names exact so `props` can be type checked.

#### constants `staticLayer` (0) and `movingLayer` (1)
Jolt "object layers". Static things (room, furniture) are in layer 0, loot is in layer 1. Used to say who collides with whom.

#### `canvasTexture(three, width, height, paint)`
Makes a texture from a 2D canvas. It creates a canvas, calls `paint(context)` if a 2D context exists, wraps it in `three.CanvasTexture` and sets sRGB color space. Returns the texture. No network. If the context is unavailable the texture is just blank.

#### `paintWindows(context, glowOnly)`
Paints two arched windows looking onto a blue sea at x centers 300 and 760: a water gradient, three light rays, a rock hill. If `glowOnly` is true it stops there (used for the emissive "glow" map, so the water seems to light itself). Otherwise it also draws the rounded stones around each arch (13 on the arch, 6 per side). Pure drawing, no return.

#### `wallTextures(three)`
Builds two 1024x512 textures: `color` (pink plaster gradient, a few stones, plus `paintWindows(..., false)`) and `glow` (black with `paintWindows(..., true)`). Returns `{ color, glow }`. Used for the back wall material (map and emissiveMap).

#### `floorTexture(three)`
A 512x512 plank texture: eight planks in two alternating oranges, a dark line at each plank bottom, and a seam at a deterministic spot `((plank * 197) % 400) + 40`. Sets repeat wrapping and repeat 2 x 1.4. Returns the texture.

#### `place(three, model, height)`
Scales a model so its height equals `height`, then moves it so it stands on the floor with its middle at the origin of a new `Group` (the "holder"). It turns on `castShadow` and `receiveShadow` for every mesh. Returns the holder. Callers then position the holder. It does not clone: callers pass `.clone()` themselves. Edge case: a model with zero height would divide by zero (not guarded, the shipped models are fine).

#### `run(host, { three, jolt, post }, loaded)`
The heart of the file. Builds the whole scene, the physics world and the loop, and returns a cleanup function. In order:
1. Renderer: WebGL, pixel ratio capped at 1.75, ACES tone mapping, soft shadows; its canvas is appended to `host`.
2. Scene and lights: dark purple background, hemisphere light, a warm "key" directional light with shadows (1024 map), a blue "sea" light from behind.
3. Room: floor box, back wall plane with the wall textures (emissive at 0.4), two pillars, three beams.
4. Props: a table `props` of `[model, height, x, y, z, turn]`. Each model is cloned, sized with `place`, added. Anything with `y === 0` and not the "coins" gets its bounding box pushed to `solids`; the chest box is cut to 42 percent of its height so the open lid does not block the falling loot.
5. Three lanterns: chain, glass, hat, tip and a point light each, hung at y 4.15; they sway later in `draw`.
6. Jolt setup: two object layers; static-vs-moving and moving-vs-moving collide, static-vs-static does not. Layer tables map to two broad phase layers. A `JoltInterface` (the world) is created, and the `settings` object is destroyed at once. Jolt objects come from WebAssembly memory and are not garbage collected, so every `new` that is not handed over must be `jolt.destroy`ed.
7. Helpers: `addBody` makes a body (friction 0.55, restitution 0.25), adds it active and returns it. `fixed(box)` makes a static box body from a three.js `Box3`. Then the floor, the back wall and all `solids` are made static.
8. `hullOf(model, height)`: builds a convex hull shape for a gem from at most about 40 sampled vertices per mesh, centered; it keeps its own reference with `AddRef` before destroying the settings, and moves the picture so its middle is at the body position. Returns `{ shape, picture }`. Three gems are made. Coins use a `CylinderShape` and a shared geometry and gold material.
9. `drop()`: every call makes one piece. Every third piece (`dropped % 3 === 2`) is a gem (kind rotates through the three gems), else a coin. The position is a small circle above the chest, using the angle `dropped * 2.39` (about the golden angle, so pieces spread evenly) and a radius `0.25 + (dropped % 5) * 0.08`. It sets a random-looking but deterministic tilt, adds the dynamic body, adds the mesh, and if more than `maxLoot` pieces are staying, marks the oldest staying piece as leaving.
10. `advance()`: one tick. Adds `step` to `time`, drops when `time >= nextDrop`, calls `world.Step(step, 1)`, then ages the leaving pieces: after `fadeTime` the body is removed and destroyed from Jolt and the mesh removed from the scene.
11. Post processing: a composer with a render pass, a bloom pass (strength 0.45, radius 0.55, threshold 0.9) and an output pass.
12. `draw()`: copies each body's position and rotation to its mesh, shrinks leaving ones, sways lanterns with sine waves, renders through the composer.
13. `size()`: sets renderer and composer size from the host, and the camera. If the card is narrower than aspect 1.9 the camera is moved back by `1.9 / aspect` so the chest and counter still fit. Calls `draw()` once.
14. Loop: `render(now)` adds the elapsed time (capped at 0.1 s, so a hidden tab does not cause a burst) to `pending` and runs `advance()` for every whole `step` (a fixed time step accumulator), then `draw()`, then asks for the next frame only if `visible`.
15. Reduced motion: if the user prefers less motion, 900 ticks are simulated up front (15 seconds) so a finished pile shows, and no loop is started.
16. Observers: `ResizeObserver` calls `size`, `IntersectionObserver` pauses and restarts the loop.
Returns the cleanup: cancels the frame, disconnects observers, destroys the world and the three scratch Jolt objects (`position`, `rotation`, `vector`), disposes the composer and renderer, forces the context loss (frees the GPU context) and removes the canvas. Gap: the gem shapes, coin shape and individual bodies are not destroyed one by one in cleanup, but destroying the world frees the bodies (unclear: whether the shapes' wasm memory is released; the code does not call destroy on them).

#### `loadKit()`
An async function. Loads, in parallel, three.js, the Jolt wasm module and the postprocessing and GLTF loader modules. Then in parallel it initializes Jolt (`joltModule.default()`) and loads every model URL in `models` through `GLTFLoader.loadAsync`. Returns `[Kit, Models]`. Any failure rejects (the caller swallows it).

#### `Physics3d({ label })` (exported)
The React component. Renders a `div` with classes `scene` and `tavern`, `role="img"` and `aria-label={label}` (the text for screen readers). In `useEffect` it watches the div with an `IntersectionObserver` with `rootMargin: "400px"`, so loading starts 400 px before the card is visible. On the first intersection it disconnects and calls `loadKit()`; when ready, and if the component is not already unmounted (`gone`), it calls `run` and keeps the returned cleanup in `stop`. Errors are ignored silently (the card stays empty). The cleanup sets `gone`, disconnects and calls `stop`. Caller: `app/page.tsx` in the physics cards list (`[c.physics.three, styles.three, Physics3d]`), where `label` is passed as the card's text.

### `Ansekai/frontend/src/components/site/pricing-plans.tsx` — the plan cards of the landing, with Paddle prices over the admin's words

A client component. The admin writes the card texts (name, price, note, perks, action) and the plans are shown in that order. If Paddle offers are known, the real price replaces the admin's price. Styles: `page.module.css` (shared with the landing) and `pricing-plans.module.css` (`intervals`, `picked`, `struck`).

#### type `Words`
Alias of `LandingContent["pricing"]`, the admin-written pricing words (`plans`, `monthly`, `yearly`, `perMonth`, `perYear`, `popular`, `trial`, `day`, `days`, `week`, `weeks`, `month`, `months`).

#### type `Props`
`words`; `ids` = the plan id of each card in the same order as `words.plans` (may be `undefined` for a card without a plan, then the admin's price stays); `featured` = booleans for the "popular" badge; `offers` = Paddle offers or `null` (then admin prices are kept); `yearly` = whether to show the month/year switch.

#### `trialTime(trial, words)`
Turns a trial like `{ interval: "day", frequency: 7 }` into text such as "7 days". It chooses the singular or plural word for day, week or month (anything else counts as month) from `words`. Only used by `PricingPlans`.

#### `PricingPlans({ words, ids, featured, offers, yearly })` (exported)
Keeps `interval` state (`"month"` default). If `yearly` is true it shows a `radiogroup` of two buttons (monthly, yearly). Then it maps each plan to a card:
- Looks up `offer = offers[id][interval]` and the monthly offer.
- If the offer has a trial: struck price = the full price, shown price = free (`money(0, currency)`), note = `words.trial` with `{time}`, `{price}` and `{every}` replaced.
- Else if there is an offer: shown price = the offer price; on the year switch the struck price is twelve times the monthly price (what twelve months would cost); note = "per month" or "per year".
- No offer: the admin's `price` and `note` are used as they are.
Each card is wrapped in `Reveal` (scroll animation, delay `index * 90` ms), shows the name, an optional "popular" badge, the price (with `<s>` for the struck one), the note, the perks list and a link to `/login` with the action text and an `Arrow`. `money` (from `@/lib/billing`) formats with `Intl.NumberFormat("en-US", { style: "currency" })` and shows no decimals when the amount is whole (for example `$10`, but `$9.99`), so prices are always English formatted. Caller: `app/page.tsx` (pricing section). Edge: a plan with an offer in one interval but not the other simply falls back to admin words for that interval.

### `Ansekai/frontend/src/components/site/rewind-shot.tsx` — a pixel art killcam showing how a room rewinds time to check a hit

A client component drawing on a `<canvas>`. It explains the room "rewind" (lag compensation): a rival runs at the shooter, the shot leaves, the room freezes, rewinds by ping plus delay, checks the hit boxes of that moment and shows a headshot. Pictures are public domain pixel art (Warped City by ansimuz) under `/landing/rewind/`. Styles: `rewind-shot.module.css` (`scene`).

#### type `Labels`
`{ saw, now }`: texts for the two tags ("what the server saw" and "now"), passed by the page from `c.rooms.rewind`.

#### constant `files` and type `Pictures`
Paths of the five images: `run` (rival run sheet), `shoot` (the shooter), `sky`, `far`, `near` (three city layers). `Pictures` has one `HTMLImageElement` per key plus `ghost`, a canvas holding the rival drawn in one flat color.

#### constants
`frameWidth` 71, `frameHeight` 67, `frames` 8 (frames in the run sheet); colors `brand`, `hitColor`, `warm`; `loop` = 6.4 s per round; `slow` = 0.25 (the replay is slowed to a quarter); `history` = 1 s the room keeps; `trail` = 0.25 s of past drawn as ghosts; `ping` = 0.068 s; `delay` = 0.05 s; `rewind` = `ping + delay` (0.118 s), how far back the room looks.

#### `runnerX(time, width, pixel)`
Where the rival is horizontally at game time `time`. It eases (ease in out quad) from 88 percent of the width to a stop point that is at least 40 percent of the width and at least `8 + frameWidth * pixel * 1.6`; the run lasts `2.6 * slow` seconds. Used for the rival now, as seen, and while rewinding.

#### `phases(time)`
Returns the story moments for the round time: `shotAt` 1.9 s; `frozen` from the shot for 2.6 s; `rewound` from 0 to 1 (starts 0.35 s after the shot, lasts 0.9 s); `ray` (the shot line) is true from 1.35 s after the shot to the end of the freeze, and `hit` (the impact mark) from 1.55 s after the shot to the end of the freeze.

#### `roundRect(context, x, y, width, height, radius)`
Begins a path of a rounded rectangle (`context.roundRect`). Caller then fills or strokes.

#### `drawRunner(context, picture, x, ground, pixel, frame, alpha)`
Draws one frame of the run sheet, flipped horizontally so the rival faces left, with given opacity, standing on `ground`. Saves and restores the context. Used for the real rival and the ghost trail.

#### `partsOf(x, ground, pixel)`
Computes the hit boxes of the rival at `x` in canvas pixels: a head circle and a body rounded box, from fixed offsets inside the frame (head at frame offset 22, radius 8; body 20x26 at 25,28), flipped to match `drawRunner`. Returns `{ head, body }`.

#### `drawHitboxes(context, x, ground, pixel, color, dashed)`
Strokes the head circle and body box from `partsOf`; dashed or solid.

#### `label(context, text, x, y, background, color)`
Draws a pill-shaped tag with centered text (bold 12px system font); width from `measureText`.

#### `drawLayer(context, picture, width, bottom, scale, offset)`
Draws a background image tiled across the width, bottom aligned, scrolled by `offset` (wrapped with a safe modulo so negative offsets work). This makes the parallax effect.

#### `draw(context, width, height, time, labels, pictures)`
Draws one whole frame for round time `time`:
- Computes `pixel` size (at least 2, `height / 110`), the ground line and the game clock `now`. During the freeze the clock stands at the shot; after the freeze it continues with the freeze time subtracted; everything times `slow`.
- `seen` = `now - rewind` (where the server looks), `lookingAt` blends from now to seen as `rewound` goes 0 to 1.
- Background fill, the three parallax layers (speeds 20, 60, 160 px per game second), a cold blue overlay while frozen, the street and a pink line.
- Rival: eight ghost frames of the past (older ones fainter), the real rival, the shooter on the left.
- While frozen: dashed white hit boxes where the rival is now, a colored hit box where the server looks (brand color, red once `hit`), and two labels (`saw` above the head, `now` below the rival).
- A muzzle flash for 0.18 s at the shot; a glowing ray from the muzzle to the head growing over 0.2 s; four white impact lines and a "HEADSHOT" tag.
- A timeline bar at the bottom: ticks for 128 ticks (long tick every 32), a head that moves back with the rewind, a filled area, and a tag with text like "-118 ms · ping 68 + 50".
- A corner badge: pause symbol when frozen, otherwise "x0.25". 
If `pictures` is null (not yet loaded) only flat shapes and bars show. Note: the word "HEADSHOT" and the ping text are hard coded English, not translated.

#### `load(source)`
Promise wrapper around `new Image()`; resolves with the image on load and rejects on error.

#### `RewindShot({ saw, now })` (exported)
The component; renders `<canvas aria-hidden="true">`. In `useEffect`: gets the 2D context; checks reduced motion; `size()` sets canvas pixel size to client size times a ratio (max 2) and a transform. `render(at)` computes the round time as `((at - started) / 1000) % loop` (or the fixed 3.6 s in reduced motion, a frozen headshot picture), calls `draw`, and requests the next frame when animated and visible. It loads all five images, builds the `ghost` canvas (the run sheet re-painted with `source-in` and a light purple color so only its shape remains) and sets `pictures`, then renders. A `ResizeObserver` calls `size` and renders; an `IntersectionObserver` pauses off screen. The effect depends on `[saw, now]`, so a label change restarts it. Cleanup sets `gone`, cancels the frame and disconnects. Image load failure: the `Promise.all` has no catch, so a missing image leaves the flat-shape version with an unhandled rejection (unclear: whether that is intended). Caller: `app/page.tsx` in the rooms section.

### `Ansekai/frontend/src/components/site/save-slots.tsx` — a game "load screen" showing files kept in the store as save slots

A server-compatible component (no `"use client"`). It illustrates the file store (Kura) as the save slots of a game. Styles: `save-slots.module.css` (`screen`, `heading`, `list`, `slot`, `scene`, `text`, `state`, `done`).

#### type `Slot`
`{ name, value, label, scene }` where `scene` is `"meadow" | "peaks" | "lake"`.

#### constant `scenes`
A record from scene name to a bit of inline SVG (160x100 view box): a sunny meadow, snowy peaks, and a night lake with a moon and stars. These are small thumbnails for each slot.

#### `SaveSlots({ heading, files, saved, slots })` (exported)
Shows the heading with a count `"{slots.length} {files}"`, then an ordered list. Each slot shows its SVG thumbnail (`aria-hidden`), the small name, bold value, label, and a green check mark with the `saved` word. Caller: `app/page.tsx`, which assigns `scene` by cycling `slotScenes[index % slotScenes.length]`. Uses the array index as the key (fine, the list is static).

### `Ansekai/frontend/src/components/site/server-browser.tsx` — a multiplayer-menu style region list with pings measured from the visitor's browser

Client component. Uses `useRegions()` from `@/lib/use-regions` (outside this part). That hook fetches `/api/site/regions` once, then pings each region's probe 5 times and returns regions sorted by ping, lowest first, with unmeasured ones last (so the "closest" is index 0; the sort lives in the hook, not here). Each measurement is the median of the rounds, and `jitter` is the average difference between rounds. Styles: `server-browser.module.css`.

#### type `Labels`
Texts: closest, server, servers, measuring, connection, jitter, webtransport, ready, missing.

#### constant `signalBars` (4) and `strength(ping)`
`strength` returns how many of 4 bars are lit: 4 for ping up to 30 ms, 3 up to 60, 2 up to 120, otherwise 1.

#### `ServerBrowser({ labels })` (exported)
- If `regions === null` (still loading): three empty placeholder rows (`aria-hidden`).
- Otherwise: `measured` is true if any region has a ping; `closest` = first region when measured. A scrolling box lists each region: name, optional "closest" word for the first row, "{healthy} server(s)", and the ping in ms or the "measuring" word, with the signal bars.
- Then a "connection" heading with two rows: jitter of the closest region (or "measuring"), and whether `WebTransport` exists in this browser (`typeof WebTransport !== "undefined"`: ready or missing).
Reading `WebTransport` during render means the server render and first browser render can differ, but the component returns the placeholder until `useRegions` answers, so this is safe in practice. Caller: `app/page.tsx` in the features section (`c.features.regions`).

### `Ansekai/frontend/src/components/site/start-link.tsx` — the "start" button that becomes "open dashboard" for signed-in people

A server component (no directive). The landing page is static, but whether someone is signed in is only known at request time. So the link is wrapped in `Suspense`: the static page ships the fallback (a link to `/login` with the label) and the real answer streams in.

#### `Resolved({ label, open })` (private async)
Awaits `getCurrentUser()` (from `@/lib/auth`: reads the request cookies and, if there are any, asks the backend `/api/auth/me`; returns null when there is no cookie or the call fails). Returns a link with class `button` to `/dashboard` with the `open` text if there is a user, otherwise to `/login` with the `label`.

#### `StartLink({ label, open })` (exported)
Returns `<Suspense fallback={login link}>` around `<Resolved>`. Callers: `app/page.tsx` twice (the top nav and the closing section).

### `Ansekai/frontend/src/components/site/stat-strip.tsx` — the four live numbers of the landing (online, matches, games, uptime)

Client component. Styles: `stat-strip.module.css` (`strip`).

#### types `Labels` and `Numbers`
`Labels`: the four captions. `Numbers`: what the server counted: `online` and `matches` can be `null` until the main has asked every member once, `games` is a number, `uptime` is a fraction (0 to 1) or `null`.

#### `compact(value, language)`
Formats a number short like a scoreboard (2.4M, 38K, 412) with `Intl.NumberFormat` compact notation and one decimal. Returns an em dash for `null` or `undefined`.

#### `StatStrip({ labels, language })` (exported)
On mount it fetches `/api/site/numbers` with `cache: "no-store"`; if the response is ok it stores the JSON. Errors are ignored (dashes stay). An `alive` flag stops a state update after unmount. Uptime is floored to two percent decimals (`Math.floor(uptime * 10000) / 10000`, so 99.999 never rounds up to 100.00) and formatted as a percent in the site language. Renders a `<dl>` of four value/caption pairs. Caller: `app/page.tsx`, only if `c.stats.visible` (the admin can hide it), with `language` from the page.

### `Ansekai/frontend/src/components/site/stories.tsx` — the customer quote cards

Server-compatible. Styles: `stories.module.css` (`stories`).

#### `Stories({ items })` (exported)
Each item is `{ quote, name, role, studio }`. It renders a list; each entry has a `blockquote`, and a footer with a round badge showing the first letter of the name (`name.slice(0, 1)`) and the name with "role, studio". An empty name gives an empty badge. Caller: `app/page.tsx`, which builds `stories` from `c.stories.items` keeping only items whose `quote` and `name` are not blank, and shows the section only if `c.stories.visible` is true and at least one item is left (so in practice the badge is never empty).

### `Ansekai/frontend/src/components/site/use-language.ts` — a hook for client pages that need the site's words

#### `useSite()` (exported)
Returns `{ words, docsUrl }`: a `Dictionary` (from `@/lib/i18n`) and the address of the docs. It starts with English and no docs, then fetches `/api/site` with an `AbortController`; if the answer has a `language` that passes `isLanguage`, it switches to that dictionary. Errors are ignored so English stays. The cleanup aborts the request. Caller: `MissingPage` in `missing-page.tsx`, the 404 page. It asks in the browser because a 404 that reads the settings on the server would keep the pages of `lib/pages` from being plain HTML.

#### `useWords()` (exported)
The `words` of `useSite()`. Callers: `app/error.tsx` and `app/global-error.tsx` (the `lost` words) and `components/legal/cookie-notice.tsx` (the `cookies` words). Trap: on a slow answer the user first sees English, then the text jumps to the site language.

### `Ansekai/frontend/src/components/site/world-layers.tsx` — a level twice, as players see it and as the shapes a room checks

Client component of the section Worlds. Styles: `world-layers.module.css`. The words come from `c.worlds`; the scene is decoration and hidden from screen readers.

It draws one race track with two scenes and one camera. The upper one is the level with its models, the lower one only its shapes, in the lines of the Worlds page of the panel. A round takes about ten seconds: the track as one piece, its shapes come out under it, a red car cuts through the pit and is taken back, it drives home, and both are one again. The steps beside it follow the round.

#### `WorldLayers({ content })` (exported)
Shows the title, the text and the steps, and keeps the step that has a background. When the card comes near the screen it calls `load()` and then `run()`.

#### `load()`
Imports three.js and reads `/models/race/track.glb`: eight models of Kenney's Starter Kit Racing (CC0) in one file of about 200 KB. Throws when a model is missing, the card then stays with its words.

#### `road(three, points, closed)` and `lane(three, out)`
A way over the track as a smooth curve: `place(meters)` says where a car is and which way it looks. `lane` is a whole lap so many meters outside of the middle.

#### `build(three, merge, loaded)`
Makes the scenes: the level, the shapes, and the claims that are drawn over the level. All still shapes become one mesh and one set of lines; only the rail that is hit stays apart to turn red (`blush`). A car above has wheels and a body that move, below it is a box.

#### `run(labels, words, tell, three, merge, loaded)`
Owns the renderer and the loop. `draw(total)` works everything out from the second of the round, so a round always looks the same: where the red car is, what its client claims (`claimed`), and how far the layers are apart. `aim(offset)` moves the camera half the gap up or down, which puts one scene above the other. Time only passes while the card is on the screen. With reduced motion it draws one picture: both layers apart and the claim that is refused.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `step` (physics-3d) | 1/60 s | fixed physics tick |
| `dropEvery` | 0.28 s | time between loot drops |
| `maxLoot` | 70 | pieces kept before the oldest fades |
| `fadeTime` | 0.4 s | shrink time of a leaving piece |
| pixel ratio cap (physics-3d) | 1.75 | renderer resolution limit |
| `IntersectionObserver` rootMargin | 400px | tavern loads before it is visible |
| frame time cap | 0.1 s | maximum time added per frame |
| reduced motion warm-up | 900 ticks | still pile for users who prefer less motion |
| friction / restitution | 0.55 / 0.25 | loot bodies |
| `loop` (rewind-shot) | 6.4 s | one round |
| `slow` | 0.25 | replay speed |
| `history` | 1 s | what the room keeps (128 ticks drawn on the bar) |
| `trail` | 0.25 s | ghost trail length (8 ghosts) |
| `ping`, `delay`, `rewind` | 0.068, 0.05, 0.118 s | illustrated lag compensation |
| `frameWidth/Height/frames` | 71 / 67 / 8 | run sheet layout |
| still picture time | 3.6 s | reduced motion shows this moment |
| canvas ratio cap | 2 | rewind canvas resolution |
| `signalBars` | 4 | bars; thresholds 30, 60, 120 ms |
| interval default (pricing) | `"month"` | initial switch position |
| reveal delay | `index * 90` ms | card animation stagger |
| stats endpoint | `/api/site/numbers` | no-store fetch |
| site language endpoint | `/api/site` | default language `en` |

## Things that bite

- Jolt objects live in WebAssembly memory. Everything created with `new jolt.X` (settings, `RVec3`, `Quat`, `Vec3`, creation settings, hull settings) must be `jolt.destroy`ed or it leaks. `run` follows this; keep it when you edit.
- A hull shape made from `ConvexHullShapeSettings` needs `AddRef()` before the settings are destroyed, or the shape is freed under the gem.
- `scene.remove` does not free geometry; loot meshes share geometry and materials, so they must not be disposed one by one.
- `rotation` (a shared `Quat`) is set before `addBody` for a tilted loot and reset right after; if you add code between, keep the reset.
- The physics step uses an accumulator capped at 0.1 s per frame; do not remove the cap or a tab returning from the background runs many ticks at once.
- Both animated scenes stop when off screen and rely on `visible` being checked before requesting a frame. A new loop must follow the same rule.
- `StartLink` must stay a Suspense around an async server component; calling `getCurrentUser()` straight in the page would make the whole landing dynamic.
- `PricingPlans` depends on `ids` having the same order as `words.plans`; changing the admin's card order without changing `ids` shows the wrong prices.
- `money` always formats as en-US, whatever the site language.
- `rewind-shot` text "HEADSHOT" and the ping label are English only.
- `useWords` fetches on every client mount; many components using it fetch many times (unclear: whether `/api/site` is cached by the browser).
- Both big scenes use `.catch(() => {})` or no catch, so failures are silent.

## How to change it

1. Add a new prop to the tavern: add a `.glb` under `public/models/tavern/`, add a key in `models` in `physics-3d.tsx`, then add a row in the `props` array in `run` (model key, height, x, y, z, turn). A `y` of 0 makes it a solid obstacle (the chest is shortened automatically; "coins" is skipped).
2. Change the loot speed or count: edit `dropEvery` and `maxLoot` at the top of `physics-3d.tsx`; for a new gem, add its model key, call `hullOf` and add it to the `gems` array (the `dropped % 3` and `% gems.length` logic follows the array).
3. Change the killcam story: edit `phases` (times of shot, freeze, rewind, ray, hit) and `loop` in `rewind-shot.tsx`; keep `loop` longer than `shotAt + 2.6`. To change the lag shown, edit `ping` and `delay`.
4. Add a new save-slot picture: add a key to `Slot["scene"]` and a new SVG in `scenes` in `save-slots.tsx`, then add the name to `slotScenes` in `app/page.tsx`.
5. Add a new stat to the strip: add it to `Labels` and `Numbers` in `stat-strip.tsx`, add a row in the array in `StatStrip`, add the field to the `/api/site/numbers` route (outside this part) and the label to the landing content (`LandingContent` stats).
