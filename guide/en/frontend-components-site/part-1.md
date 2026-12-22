# frontend-components-site — part 1: landing page widgets (code-tabs to physics-2d)

## What this part is

Ansekai is a game backend: a service that runs rooms, storage, plugins and more for online games. Its public website (the "landing page") is a Next.js app in `Ansekai/frontend`. The folder `Ansekai/frontend/src/components/site` holds the visual pieces (widgets) of that landing page. This part covers the first 13 files, in alphabetical order: `code-tabs`, `connection-lanes`, `engine-strip`, `faq`, `game-marquee`, `gauge`, `hero-village`, `kumi-preview`, `kumi-tour`, `launch-chart`, `lost-page`, `network-status` and `physics-2d`.

Almost all of them are "presentational": the page (`src/app/page.tsx`) or the error pages pass in text and data as props, and the widget only draws. A few of them draw by hand on a `<canvas>` (connection-lanes, physics-2d) or in WebGL through three.js (hero-village). Kumi is the visual (node graph) scripting editor of Ansekai; `kumi-preview` and `kumi-tour` only show a picture of it. Each widget has a CSS module next to it (same name plus `.module.css`).

Two words used below: a "client component" is a React component with `"use client"` at the top, so it runs in the browser and may use state and effects. A "server component" has no such line and is rendered on the server. Files with `"use client"` here: code-tabs, connection-lanes, faq, gauge, hero-village, kumi-tour, launch-chart, network-status, physics-2d. Without it: engine-strip, game-marquee, kumi-preview, lost-page.

## How it works from start to finish

```
src/app/page.tsx (landing)           src/app/not-found.tsx, error.tsx, global-error.tsx
   |                                       |
   | passes text + data (props)            | LostPage(code,title,text,ways,go)
   v                                       v
 EngineStrip, Faq, GameMarquee,         lost-page.tsx
 Gauge, KumiTour(+KumiPreview),
 NetworkStatus, ConnectionLanes,
 CodeTabs, LaunchChart, Physics2d, HeroVillage
   |
   +-- data from src/lib/site-data.ts  (codeSamples, launchNight)
   +-- data from /api/site/status      (NetworkStatus; route added by add_status_routes in backend/src/site/status.cpp)
   +-- regions from src/lib/use-regions (NetworkStatus ping bars)
```

Animated widgets share one pattern: create an `IntersectionObserver` so animation runs only while the widget is on screen; a `ResizeObserver` to resize the canvas; and a check of `prefers-reduced-motion` so people who ask for less motion get a still picture. All of them clean up (cancel the animation frame, disconnect observers, dispose GPU or physics objects) in the effect cleanup.

## Files

### `Ansekai/frontend/src/components/site/code-tabs.tsx` — tabbed code window for the landing page

Shows a window with one tab per language and the sample code under it. The samples come from `codeSamples` in `@/lib/site-data` (real code of the Web SDK and of a room). Style: `code-tabs.module.css`.

#### `CodeTabs({ fill = false })`
Client component. State `active` is the index of the picked sample (starts at 0). Renders a button group (`aria-label="Language"`) with `aria-pressed` on the active button, then `<pre key={active}><code>` with the code. The `key={active}` makes React remount the block on a tab change, which lets CSS replay an animation (unclear: whether the CSS actually animates it; only the key is visible in the TSX). `fill` adds the `fill` class: the window takes the height of the box around it and the code scrolls inside, so the window never sets the height of its row. Called from `app/page.tsx`. No network or storage.

### `Ansekai/frontend/src/components/site/connection-lanes.tsx` — canvas animation that explains connection modes

A picker of connection modes (for example HTTP, WebSocket, WebTransport; the real names come from the `modes` prop) and a canvas that shows packets travelling from a player (gamepad icon) to a room (server rack icon), with a "net graph" like in a shooter game under the roads. It teaches one idea: on ONE reliable road a lost packet makes every packet behind it wait (head-of-line blocking); on SEPARATE roads (datagram style) a lost packet is simply dropped and nobody waits. Style: `connection-lanes.module.css`.

#### Types `Mode`, `Labels`
`Mode = { name, text, browsers, lost }`. `browsers` is "yes" or anything else (works in browsers or not). `lost` is the string "drops" when the mode drops lost packets; any other value means the mode waits. `Labels = { browsers, lost, waits, drops }` are translated words.

#### Constants
`brand` (#7b6dff, normal packet), `lostColor` (#ff5f6d), `resentColor` (#ffb37a, a packet sent again), `replyColor` (#5fd1b0, HTTP answer and rack light). `every = 0.16` seconds between two packets; `travel = 1.05` seconds from player to room; `resend = 0.55` seconds until a reliable road notices the loss and sends again; `graphSeconds = 3.2` is the width of the graph in time.

#### `jitter(index)`
Pure. A deterministic pseudo-random number between 0 and 0.12 from `sin(index*12.9898)*43758.5453` (the well-known shader trick). Same packets every time, "so the graph breathes". Used by `packet`.

#### `isLost(index)`
Pure. True when `index % 11 === 5`: every 11th packet is lost, always the same ones.

#### `type Packet`
`{ index, sent, arrives, delivered, lane, lost }`. `delivered` is null when the packet never gets delivered.

#### `packet(index, separate, ordered)`
Computes the timing of one packet. `sent = index*every`; `arrives = sent + travel + jitter`. If `separate` and lost: `delivered = null`. If lost on a reliable road: `delivered = sent + resend + travel + jitter(index+7)`. Otherwise `delivered = arrives`. On a reliable (not separate) road, delivery is ordered: `delivered = max(delivered, ordered(index-1) ?? 0)`, meaning a packet cannot be handed over before the one in front of it. `lane` is `(index % 3)` for separate roads, else always 1 (the middle). Returns the Packet. `ordered` is a callback that returns the delivery time of an earlier packet (recursion through the cache in `draw`).

#### `pointOn(lane, progress, width, top, height, separate)`
Pure. Position on a road: x goes from 64px from the left to 64px from the right with `progress` (0..1); y is the middle of the track plus a sine bend (`sin(progress*PI)*offset`) so separate roads bow like map paths. `offset = (lane-1)*height*0.3` when separate, else 0.

#### `drawNode(context, x, y, kind)`
Draws a 52x52 rounded dark square. `kind "player"` adds a white gamepad (rounded body, two dark thumbs). `kind "room"` adds three server rack bars with green lights. Uses `save/restore`.

#### `draw(context, width, height, time, separate, replies)`
Draws one frame for time `time` (seconds). Steps in order: clear; dashed roads (only lane 1 if not separate, three lanes if separate); build a cache of packets for indexes from `floor((time-6)/every)` to `floor(time/every)`, using `ordered` recursion (it stops following earlier packets older than `time-8`, returning null); for each packet: a lost packet is drawn travelling until 45% of the way, then breaks into 7 red pieces over 0.45s; on a reliable road its resend (orange) flies again from `sent+resend`; a normal packet flies, and if it arrived but is not yet delivered it waits at the door (shifted left by `34 + waiting*30` px, with a blinking ring), counted by `waiting`; if `replies` (HTTP) a green reply packet flies back for `0.9*travel` seconds after delivery. Then draws the two nodes (player 30px left of the road start, room 30px right of its end), and the net graph: a translucent panel, one 4px bar per packet in the last `graphSeconds`; a dropped packet is placed on the graph at `sent + travel*0.6` as a short red mark at the bottom; bar height is `min(46, max(6, 8 + (took - travel - 0.12)*70))` where `took = delivered - sent`; bars are red when `took > travel + 0.2` (it waited), else brand color. No side effects outside the canvas. Called by the render loop of `ConnectionLanes`.

#### `drawRing(context, x, y)`
Blinking orange outline around a waiting packet; alpha `0.5 + sin(performance.now()/120)*0.4`.

#### `drawPacket(context, x, y, color, alpha, size = 1)`
A glowing rounded rectangle (26x16 times `size`) with shadow blur 12.

#### `ConnectionLanes({ modes, labels })`
Exported client component. State `picked` starts at `min(2, modes.length-1)` (third mode by default). `drops = mode.lost === "drops"`, `replies = mode.name === "HTTP"` (a name compare, so renaming that mode in the data would silently turn off the replies). An effect (re-run when `drops` or `replies` change) gets the 2d context; computes `still` from reduced-motion; `started = now - 4000` so the animation begins already 4 seconds in (roads are full); `size()` sets the canvas pixel size with a device pixel ratio capped at 2; `render(at)` draws at `(at-started)/1000` seconds, or the fixed time 6.3 when reduced motion, and re-schedules `requestAnimationFrame` only while visible and not still; a `ResizeObserver` resizes and redraws; an `IntersectionObserver` pauses/resumes. Cleanup cancels the frame and disconnects both. If `mode` is missing (empty list) it returns null. Renders: radio-group buttons (`role="radio"`, group `aria-label` is `labels.lost`), the canvas (`aria-hidden`), the mode's text, and a facts list: browsers support (check mark or dash) and what happens on loss (`labels.drops` or `labels.waits`). Edge: `modes` empty gives `picked = -1`... `Math.min(2, -1)` is -1, `modes[-1]` undefined, so null is returned (safe).

### `Ansekai/frontend/src/components/site/engine-strip.tsx` — strip of game engines under the hero

Server-safe component. Style: `engine-strip.module.css`.

#### `type Engine`
`{ name, status, state }`.

#### `EngineStrip({ label, engines })`
Renders a `<nav aria-label={label}>` with a label span and a list; each engine is a link to `#engines` (the section of the page that tells more) with `data-status={status}` (CSS colors by status), the name in `<b>`, and a small dot (`<i>`) plus the `state` text. All links go to the same anchor. Called in `app/page.tsx` when `c.highlights.visible` and the engine list is not empty.

### `Ansekai/frontend/src/components/site/faq.tsx` — accordion of questions

Style: `faq.module.css`.

#### `Faq({ items })`
Client component. State `open` is the index of the open item or null; only one answer is open at a time; clicking the open one closes it. Each item: `<h3><button aria-expanded aria-controls="faq-N">` and a `div#faq-N` with the answer. The `opened` class is what CSS uses to slide the row height. The answer is always in the DOM (good for search and screen readers; hiding is CSS). Ids are `faq-0`, `faq-1`... so two Faq components on the same page would clash (unclear: the page uses only one as far as this chunk shows).

### `Ansekai/frontend/src/components/site/game-marquee.tsx` — endless scrolling list of game names

Style: `game-marquee.module.css`.

#### `GameMarquee({ label, games })`
Renders the list twice (`[...games, ...games]`) so a CSS animation that moves by half the width loops without a seam. The second copy gets `aria-hidden` so screen readers read each game once. Keys are the index. Each item: name in `<b>`, genre in a span. The animation itself lives in the CSS.

### `Ansekai/frontend/src/components/site/gauge.tsx` — racing dial that climbs when visible

Style: `gauge.module.css`.

#### Constants `circumference`, `sweep`
`circumference = 2*PI*88` (radius 88 in a 200x200 viewBox); `sweep = 0.75` — the dial covers three quarters of the circle, like a rev counter.

#### `type GaugeProps`
`{ value: string, label: string, fill: number }`. `fill` is 0..1, how far the needle climbs.

#### `Gauge({ value, label, fill })`
Client component. State `running` (false at first). An effect creates an `IntersectionObserver`; when the element is first seen, it sets `running` true and disconnects, so it plays once. `track = circumference*0.75`; `offset = track*(1 - (running ? fill : 0))`. Draws two circles rotated 135 degrees (so the gap is at the bottom): the grey track and the coloured fill (stroke-dasharray of `track circumference`, dashoffset `offset`); and a needle group rotated `135 + fill*270` degrees when running. The CSS transitions animate the change. Below the SVG: the big `value` text and the `label`. The SVG is `aria-hidden`; the text carries the meaning. Called in `app/page.tsx` with fills from `gaugeFills`.

### `Ansekai/frontend/src/components/site/hero-village.tsx` — 3D snowy village behind the hero

The biggest file. It draws a low-poly snowy village at dusk with three.js (a WebGL library), warm lit windows, falling snow and a toy train. Models are the Kenney Holiday Kit (CC0), all merged into one file `/models/village/village.glb` (about 280 KB instead of 38 files). Until the 3D is ready, a still poster image shows. Style: `hero-village.module.css`.

#### Constants
`pack = "/models/village/village.glb"`. `posters = { desktop: "/landing/village-desktop.webp", phone: "/landing/village-phone.webp" }`. `models` maps short names (wall, corner, window, windowB, doorway, roofSlope, chimney, roofGreen, chimneyGreen, porch, logs, locomotive, tender, wagon, presentB, patch, ridge, gable, pine, pineB, pineC, festive, snowman, lantern, reindeer, sled, present, presentRound, rocks, rocksLarge, rocksSmall, fir, pile, bunker, fence, bench, wreath, lights) to the scene names inside the glb (for example `cabin-wall`, `tree-snow-a`). `sky` (top/middle/horizon colors) and `fog` (0xe8cbe3). `frameMs = 1000/30`: it renders at most 30 frames a second ("more would only warm the machine").

#### Types `Three`, `Object3D`, `Model`, `Asset`, `Merge`
Type aliases. Three is imported only as a type at the top; the real library is loaded dynamically, so it stays out of the first JS bundle.

#### `HeroVillage({ className })`
Client component. State `ready`. Calls `preload(pack, {as:"fetch", ...low priority})` from react-dom so the file starts downloading with the page. An effect loads in parallel `three`, `GLTFLoader`, `SkeletonUtils`, `BufferGeometryUtils` and the meshopt decoder (the file is meshopt-compressed); loads the glb; builds `assets` by finding each wanted scene by name (if one is missing it throws `the pack has no <name>` and the catch silently leaves the poster); if not cancelled calls `start(...)` and sets `ready`. Cleanup sets `cancelled` and calls `stop()`. Renders a div with `data-ready={ready}` (CSS cross-fades poster to canvas), `aria-hidden`, and a `<picture>` with a phone poster for tall screens (`max-aspect-ratio: 1/1`) and a plain `<img>` desktop poster (`fetchPriority="high"`, plain img so the optimizer adds no step). Errors are swallowed on purpose.

#### `start(element, three, clone, merge, assets)`
Sets up and runs the scene; returns a stop function. Creates a WebGLRenderer (antialias, pixel ratio capped at 1.5, VSM shadows, `autoUpdate = false` and one `needsUpdate = true`: shadows are drawn once because the village does not move, ACES tone mapping). Scene: gradient background, linear fog 30..95, hemisphere light, one moon directional light with a 1536 shadow map, bias -0.0008 and normalBias 0.04 (stops striped self-shadowing). Calls `build` and `snowfall`. Camera: perspective, near 8, far 140 (near plane close to the nearest object keeps depth precise so touching faces do not flicker). `resize()`: sets size, aspect, and on narrow screens (aspect below 1) a fov of 44 and look height 8.6, else 36 and 6.5; then renders. `render(time, delta)`: camera fixed at (-4,10,40) looking at (-3, look, -4) (any drift shimmers thin logs), updates movers and snow, renders. `loop(stamp)`: requestAnimationFrame; skips when not visible or when less than `frameMs` passed; uses a three Timer; delta is clamped to 0..0.1. A ResizeObserver and an IntersectionObserver (visible flag). With reduced motion it renders only the one still frame and no loop. Stop function: cancels the frame, disconnects observers, disposes geometry and materials of every Mesh and Points, disposes the background texture and the renderer, removes the canvas.

#### `gradient(three)`
Makes a 4x256 canvas with a vertical gradient (stops at 0, 0.5, 0.72, 1 using `sky`) and returns a CanvasTexture in sRGB. The dusk sky.

#### `snowfall(three, scene)`
900 flakes as a `Points` object. Initial positions are random in x (-30..30), y (0..18), z (-30..28); speeds 0.5..1.3. Flake texture is a 32px radial-gradient canvas. Returns `{ update(delta) }`: moves each flake with a sine wind in x and drift, falls by `speed*delta`; below y = 0 it restarts at y = 18 with a new random x; flags `needsUpdate`. Uses Math.random, so snow differs per visit.

#### `bake(three, merge, scene, apart)`
Performance step. Merges every still mesh into one mesh per material (a few hundred draw calls become a handful). Skips meshes whose ancestor is in `apart` (moving things and the ground). All models share one colormap material, so the first material with a `map` becomes the shared "atlas" key. For each mesh: copy geometry (non-indexed), convert small normalized integer attributes (position/normal/uv) to Float32 (world coordinates do not fit integers), apply the world matrix, fix mirrored pieces (negative determinant) by swapping two corners of each triangle, drop all attributes except position/normal/uv, add empty uv or computed normals if missing. Then removes the original meshes, merges each group, disposes temporaries, and adds the merged meshes with cast and receive shadow. Skips meshes with array materials.

#### `build(three, clone, merge, assets, scene)`
Builds the village and returns `{ update(time) }` for the movers. Steps: turn on shadows and set roughness 0.85 / metalness 0 on all asset materials; a `warmth` emissive material (the lit rooms); helper `piece(name, parent, x, y, z, turn, scale)` clones an asset and places it; helper `cabin(x, z, long, turn, scale, lodge)` builds a house from wall, window, corner, doorway pieces per floor (lodge: two floors, log corners, porch, green roof), a roof row with ridge and a chimney on cell 1 (alternating cells lifted 0.012 so overlaps do not z-fight), four gables (inset 0.03, the mirrored halves by `scale.x = -1`), a wreath, and an inner emissive box so windows glow. Then: a 200x200 snow ground plane; eight cabins at fixed spots; 17 fixed trees (random rotation); 110 scattered trees and rocks from a seeded generator (`seed = 7`, Park-Miller `*16807 % 2147483647`, so the same every visit), rejecting spots in the open square (`abs(x)<13 && z>-16`), near a house (< 4.5), or in front (`z > 9 - abs(x)*0.1`); the square with a decorated tree, two torus rails, 40 sleepers, a four-car train (`locomotive, tender, wagon, wagon`) moving on a circle of radius 2.7 at speed 0.35 rad/s with gaps `[0, 0.36, 0.7, 1.08]`, five presents; six snow patches; snowman, bench, sled, presents, a reindeer whose heading sways, rocks, pile, bunker, fences, lights, four lanterns. The train, reindeer and ground go into the `apart` set, their shadow casting is turned off (a drawn-once shadow map would leave a stale shadow), then `bake` runs. Note the `houses` list for avoiding trees differs slightly from the cabin list (second house is at (2.6,-1.8) versus cabin (3.4,-2.4); fifth at (-2.6,-10) vs -10.6), so it is approximate.

### `Ansekai/frontend/src/components/site/kumi-preview.tsx` — a drawn Kumi graph inside an editor window

A static SVG that looks like the Kumi editor showing a Box2D room tick: "On tick" runs "Step" (physics step) and then "Set state". Style: `kumi-preview.module.css`. Server-safe, no state. Which part lights up is decided by CSS from the `data-kumi-step` attribute that `KumiTour` puts on the section around it (the CSS classes `.card[data-physics]`, `.wire[data-gone]`, `.flow`, `.mistake` are used; the exact rules are in the CSS, not read here).

#### Colors
`ink`, `blue`, `pink`, `grey`, `world`, `body`, `gold`, `physics`: pin colors by data type. The `ink` color is the "flow" pin (execution order); other colors are value types.

#### `type PinLook`, `type Card`
A pin is `{id,label,color}`. A card (node) is `{id,title,dot,x,y,width,inputs,outputs,symbol?}`. `symbol` makes a small icon-style card instead of a titled one.

#### `cards`
Six nodes: On tick (outputs next, Seconds), Get world, Step (inputs run, World, Seconds), Get ball, Position (input Body), Set state (inputs run, Key "ball", Value). Titles are hard-coded English (not translated).

#### `wires`
Six connections `[fromCard, outPin, toCard, inPin]`: tick->step run, step->state run, tick seconds->step seconds, getWorld->step world, getBall->position body, position->state value. The last one (`at` to `state`) gets `data-gone`: the final tour point hides it to show a "lost wire" mistake.

#### `headHeight = 34`, `rowHeight = 24`
Layout numbers.

#### `pinAt(card, id, side)`
Returns the x,y of a pin: x is the card's left edge for inputs or right edge for outputs; y is below the header plus `index*rowHeight` (symbol cards use a fixed spot). Returns y based on index -1 if the pin id is not found (no guard).

#### `heightOf(card)`
60 for symbol cards, otherwise header + 14 + rows * 24 where rows is the larger of inputs or outputs.

#### `physicsCards`
Set of ids `step` and `at`: the physics nodes, highlighted by the first tour point ("the nodes are the API of the server").

#### `KumiPreview({ mistake })`
Renders the window: a bar with three lights, the title "bounce", a "room" kind label; then an SVG (viewBox 916x220, `role="img"`, aria-label "On tick → Step → Set state") with a dotted background pattern, the wires as cubic bezier paths (control pull `max(40, dx/2)`; colored by the source pin; flow wires thicker), the cards (white rounded rects, dot, title, divider, pins as small rounded rects, labels), and the mistake group: a red outline over "Set state", a red circle at its Value pin and a light red pill (fill `#fde8e8`) with the `mistake` text (a translated string from props). Throws if a wire names an unknown card or pin (non-null assertions), but the data is constant here.

### `Ansekai/frontend/src/components/site/kumi-tour.tsx` — tabbed tour that drives KumiPreview

Style: `kumi-tour.module.css`.

#### `type Point`
`{ title, text }`.

#### `KumiTour({ title, text, points, children })`
Client component. State `step` (0 at start). Renders `<section id="kumi" data-kumi-step={step}>` (the anchor `#kumi` is used for links on the page; the attribute is read by CSS and lights parts of `KumiPreview`, which is the `children` in `page.tsx`). Shows the heading and text, a tablist with numbered buttons ("01", "02"...), a `role="tabpanel"` paragraph with `aria-live="polite"` showing `points[step].text`, and a stage div for the children. Tabs have `aria-selected`, but not `aria-controls` / roving focus.

### `Ansekai/frontend/src/components/site/launch-chart.tsx` — line chart of players online on a launch night

Style: `launch-chart.module.css`. Data: `launchNight` from `@/lib/site-data` (25 numbers, thousands of players, one per half hour starting 18:00).

#### Constants
`ceiling = 500` (top of the chart in K), `gridLines = [100,200,300,400]`, `axisHours` labels (18:00, 21:00, 00:00, 03:00, 06:00), `peak`, `peakIndex`, `last` (computed from the data).

#### `x(index)`, `y(value)`
Convert to percent: x is `index/last*100`, y is `100 - value/ceiling*100`.

#### `line`
SVG path string built once at module load (M and L commands).

#### `hour(index)`
Label for a point: start 18:00, 30 minutes per index, hours mod 24, minutes "00" or "30".

#### `LaunchChart({ peakText, caption, online })`
Client component. State `hovered` (index or null). `move` (pointer move on the plot) maps the pointer x to the nearest index, clamped to 0..last. The active `point` is the hovered one or the peak. Renders a figcaption with the peak `{peak}K` and `peakText`; the plot with grid labels, an SVG (viewBox 100x100, `preserveAspectRatio="none"`, gradient fill under a purple #5b4bff line, non-scaling stroke), a vertical cross line, a dot, and a tooltip (flips to the left when `x(point) > 72`); an axis row; and a visually hidden table (`caption`, hour and value for each point) for screen readers. Pointer leave resets to the peak. The gradient id `launch-fill` is global: two charts on one page would share it.

### `Ansekai/frontend/src/components/site/lost-page.tsx` — shared layout for 404, error and global error pages

Style: `lost-page.module.css`. Uses `Logo` and `Arrow` components. Imported by `app/not-found.tsx`, `app/error.tsx` and `app/global-error.tsx`.

#### `type Icon`, `type Way`
Icon is one of home, panel, docs, retry, mail. `Way` is exported (the error pages build arrays of it). `Way = { title, text, icon, tone: "brand"|"green"|"pink", href?, onClick? }`: a way out, either a link or a button (for example "try again").

#### `paths`
Record of SVG path drawings for each icon.

#### `Card({ way, go })`
Private. Renders the card content (icon with `data-tone`, title, small text, an arrow with `aria-label={go}`). If `way.onClick` it is a `<button>`; else if `href` starts with "/" it is a Next `Link` (client navigation); else a plain `<a>` (external or mailto). Edge: a Way with neither onClick nor href renders `<a href={undefined}>`.

#### `LostPage({ code, title, text, ways, go, warm = false })`
Header with the logo (links to "/") and the error `code` in the corner; main with an h1 title, a text, and a nav (`aria-label={title}`) of cards keyed by `way.title` (titles must be unique). `data-warm` is the `warm` flag (CSS picks a warmer look). `app/error.tsx` and `app/global-error.tsx` pass `warm`; `app/not-found.tsx` does not. Imports: `Logo` from `@/components/logo`, `Arrow` from `@/components/ui/arrow`.

### `Ansekai/frontend/src/components/site/network-status.tsx` — live ping bars and a per-day uptime strip

Shows two cards: ping of each region as this browser measures it, and an uptime history with incidents. Style: `network-status.module.css`. Data: the hook `useRegions` (from `@/lib/use-regions`, gives regions with `ping` or null) and `GET /api/site/status` (no-store fetch).

#### `type Labels`
All translated strings, some with placeholders `{n}` (minutes, hours) and `{region}` (regionDown).

#### `type Incident`, `type Status`
Incident: `{id, kind: outage|maintenance|notice, cause, title, region, startedAt, endedAt|null}`. Status: `days [{day, checked, down}]` (counts of checked minutes and down minutes per day), `uptime` (0..1 or null), `incidents`, `outages`, `longestSeconds`, `operational`, `fetchedAt` (added by the client with `Date.now()`; ongoing incidents last until that moment).

#### `badShare = 0.05`
Below 5 percent down minutes a day reads as a hiccup (degraded style); at or above it, as an outage (down style).

#### `useStatus()`
Hook. Fetches `/api/site/status` once on mount with `cache: "no-store"`; non-OK gives null; errors are swallowed; an `alive` flag stops setState after unmount. Returns the status or null (still loading or failed).

#### `duration(labels, seconds)`
Rounds to minutes (at least 1); under 120 minutes shows `labels.minutes` with `{n}`; else hours.

#### `incidentTitle(labels, incident)`
Uses `incident.title` if set; else for cause `region_down` the template `regionDown` with the region; for cause `stopped` the `stopped` label; else an empty string.

#### `NetworkStatus({ labels })`
Ping card: `slowest = max(1, all pings)`; each region row shows name, `"<ping> ms"` or "…" while null, and a bar of width `max(4, ping/slowest*100)` percent (0 when null). Status card: `state` is null while loading, "degraded" if not operational, "maintenance" if an ongoing maintenance incident has started, else "operational"; shows an icon (check, "!" or gear) and text. The timeline has one button per day colored by `kind`: empty (no checks), down (share >= badShare), degraded (share > 0), or none; `aria-label` has the date and uptime percent with two decimals. Hover, focus and blur set `hovered`; the tooltip shows the UTC date, uptime for the day (or noData), and up to 3 incidents that touched that day (`incidentsOf(day)` uses UTC day bounds, ongoing ones end at `now`), or the `quiet` label if none (shown only for a day that has checks). The tooltip position uses the CSS variable `--at`. Facts: uptime (floored to two decimals, "—" if null), incident count (`outages`), longest outage as a duration. Called from `app/page.tsx`.

### `Ansekai/frontend/src/components/site/physics-2d.tsx` — rainy night street simulated with Box2D

A canvas where cars drive in two lanes, slow for people on crossings, and boxes that fell on the road get pushed aside. Physics is Box2D v3 compiled to WebAssembly (`box2d3-wasm/compat`); art is Future City 27 by knekko (CC0), three PNGs. Style: `physics-scenes.module.css` (shared with the 3D physics card, whose file is in the other part). Nothing starts until the card is within 400px of the screen.

#### Constants
`step = 1/60` (fixed physics step), `meter = 8` (map pixels per world meter), `files` (city, cars, people PNG paths under `/landing/physics/`), `road` (lane x positions and edges: center 202, down 193, up 211, left 183, right 222), `crossings = [121, 186]` (y of the zebra crossings), `focus = 150`, `carFrames` (x offset and width of eight car sprites in the sheet), `peopleColumns`, `lamps`, `neon` (position and color of glowing signs), `boxSpots` (where crates are placed).

#### `load(source)`
Returns a Promise of an `HTMLImageElement`; rejects on load error.

#### `run(canvas, box2d, pictures)`
Starts the whole simulation and returns a stop function. Inside:
- Creates a world with zero gravity (seen from above). Wasm objects (`b2Vec2`, defs, shapes) must be freed with `.delete()`; the code does so right after use.
- `body(type, x, y, halfWidth, halfHeight, options)`: makes a body at pixel position (converted to meters) with a circle or a rounded box shape (friction 0.4); options `round`, `damping` (linear and angular), `locked` (locks rotation). Returns the body id.
- `where(id)`: position in pixels; `push(id, x, y)`: sets velocity from pixels per second.
- State: `cars`, `walkers`, `crates`, `ripples`, `time`, timers `nextCar`, `nextWalker`, `nextCrates`, counter `made` (also drives the variety in a deterministic way), `view` (visible top and bottom of the map).
- `placeCrates()`: destroys the old crates and makes three dynamic ones with damping 2.2. Called at start and every 30 seconds.
- `addCar()`: lane 1 (going down) unless `made % 3 === 1`; cruise speed `26 + (made*7 % 5)*4`; spawns just outside the view; rotation locked.
- `addWalker()`: kinematic circle body, direction alternates, y at a crossing; they cross at 9 px/s.
- `advance()`: one fixed step. Spawns cars (every 1.4 to about 3 s), walkers (every 5 to 8 s), resets crates; moves walkers and destroys them after they leave the road; each car slows to zero when another car in its lane is less than 26 ahead, or a person is within 11 px sideways and 4..30 ahead, and eases speed toward cruise (`step*2.4`), then is steered back to its lane x; cars past the view edge by 24 are destroyed; crate fade-in; `b2World_Step(world, step, 4)`; adds 3 rain ripples per step; ripples live 0.7s.
- `glow(...)`: a radial gradient light.
- `draw()`: scale `pixel = max(2, round(height/focus), ceil(width/mapWidth))`, map offset keeps the road centered while the map fills the card; sets `view`; draws map, ripples, crates (rotated from the body rotation), walkers (sprite frame from `walked*6 % 3`), then additive lights (headlights, lamps breathing, neon opposite phase), then cars (rotated 180 degrees when going down), a haze gradient and 40 rain streaks. Image smoothing off for the pixel-art look.
- `size()`: canvas size with ratio capped at 2, redraw.
- Loop: `render(now)` accumulates time (each frame capped at 0.1s) and runs `advance` in 1/60 chunks, then `draw`. With reduced motion it advances 420 steps once and draws a still frame. The loop's first frame is started by the IntersectionObserver callback (it fires once on observe); resize and visibility observers pause the loop off screen.
- Stop: cancels the frame, disconnects observers, deletes the zero vector and destroys the world. (Bodies die with the world.)
- Returns `() => {}` if no 2d context.

#### `Physics2d({ label })`
Exported client component. An `IntersectionObserver` with `rootMargin: "400px"` waits for the card to come near; then disconnects and loads the Box2D module (`default()` initializes the wasm) and the three images in parallel; when ready and not already unmounted (`gone`), calls `run` and keeps its stop function. Errors are swallowed (an empty canvas stays). Cleanup sets `gone`, disconnects and calls `stop`. Renders a `<canvas>` with `role="img"` and `aria-label={label}` and classes `scene` and `night`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `pack` (hero-village) | `/models/village/village.glb` | One merged model file, about 280 KB |
| `frameMs` (hero-village) | 1000/30 | Village renders at most 30 fps |
| pixel ratio cap (hero-village) | 1.5 | Renderer resolution cap |
| snow `count` | 900 | Flakes |
| scatter placed | 110 | Trees and rocks, seed 7 |
| `ceiling` (launch-chart) | 500 | Chart top in K players |
| `badShare` (network-status) | 0.05 | Day with 5 percent or more down minutes is "down" |
| `/api/site/status` | fetched once, no-store | Source of uptime data |
| `every`, `travel`, `resend` (connection-lanes) | 0.16, 1.05, 0.55 s | Packet spacing, flight time, resend delay |
| `graphSeconds` | 3.2 | Width of the net graph |
| lost packet rule | `index % 11 === 5` | Every 11th packet is lost |
| `step`, `meter` (physics-2d) | 1/60 s, 8 px | Fixed physics step and scale |
| Box2D substeps | 4 | Argument of `b2World_Step` |
| crate reset | 30 s | Crates return to their spots |
| IntersectionObserver margin (physics-2d) | 400px | Starts loading before it is visible |
| `sweep` (gauge) | 0.75 | Dial covers 270 degrees |
| device pixel ratio cap (canvas widgets) | 2 | Sharpness vs cost |

## Things that bite

- Every animated widget must clean up in its effect: cancel frames, disconnect observers, and (hero-village, physics-2d) free GPU or wasm objects. Box2D wasm objects need an explicit `.delete()`; forgetting leaks wasm memory.
- hero-village: the glb scene names must match the `models` map exactly or the 3D silently never appears (the poster stays). Shadows are drawn once, so anything that moves must have `castShadow` false and be in the `apart` set. The camera is fixed on purpose.
- `bake` must run after all pieces are placed; pieces added later will not be merged.
- connection-lanes: `replies` depends on a mode named exactly `"HTTP"`, and "drops" on the `lost` string being exactly `"drops"`.
- ids that are global in the page: `faq-N` (Faq), `launch-fill` (LaunchChart gradient), `kumi-dots` (KumiPreview pattern), `#kumi` and `#engines` anchors. Duplicating a widget on one page would clash.
- KumiPreview colors parts only through CSS and the `data-kumi-step` attribute of KumiTour's section; they must stay in sync with the number of points in the page content.
- network-status: days are counted in UTC (same as the server). Incident titles can be empty for unknown causes.
- Reduced-motion users get a still frame everywhere; keep that path when changing loops.
- Text in KumiPreview cards ("On tick", "Step") is not translated.

## How to change it

- To add a language to the code tabs: add an entry `{ label, code }` to `codeSamples` in `src/lib/site-data.ts`; `CodeTabs` picks it up with no change.
- To add a new connection mode: add it to the `modes` list the landing page passes to `ConnectionLanes` (the page content, with `name`, `text`, `browsers`, `lost`); set `lost: "drops"` for datagram-like behavior. If the mode should show replies like HTTP, change the `replies` rule in `ConnectionLanes`.
- To add a model to the village: add the model to the glb pack, add a short key and the scene name to `models` in `hero-village.tsx`, then place it with `piece(...)` inside `build` before `bake` runs (and add it to `apart` if it moves).
- To change the Kumi picture: edit `cards` and `wires` in `kumi-preview.tsx`; if you add a node that a tour point should highlight, add its id to `physicsCards` or add a CSS rule in `kumi-preview.module.css` keyed by `data-kumi-step`.
- To add a new way on an error page: push a `Way` object (title, text, icon, tone, href or onClick) into the `ways` array of the page (`app/not-found.tsx`, `app/error.tsx`, `app/global-error.tsx`); for a new icon add it to the `Icon` type and the `paths` record in `lost-page.tsx`.
