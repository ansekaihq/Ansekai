# frontend-components-site: module index

## What this module is

Ansekai is a game backend: a service that runs rooms, storage, plugins and more for online games. Its public website, the landing page, is a Next.js (React) app in `Ansekai/frontend`. This module is the folder `Ansekai/frontend/src/components/site`. It holds the visual pieces (widgets) of the landing page and of the error pages: the scene behind the headline (a picture and its video), a 3D tavern, a rainy 2D street, a killcam, charts, a FAQ, pricing cards and a few small helpers.

Almost everything here is display only. The page passes in words and data as props and the widget draws. A few widgets fetch small things from the backend on their own (numbers, status, site language, regions).

Words you will meet. Tsunagi is the io_uring network engine under the backend. Kura is the object store. Kumi is the visual (node graph) and Luau scripting of Ansekai. "Main" is the central server that owns the database and the admin; a "node" is an extra server in a region. A "room" is a live match. A "client component" has `"use client"` and runs in the browser; a "server component" is rendered on the server.

## Where it sits

```
src/app/page.tsx  ----props---->  components/site/*  ----fetch---->  backend (C++)
src/app/not-found.tsx -> MissingPage -> LostPage, useSite
src/app/error.tsx, global-error.tsx -> LostPage, useWords
components/legal/cookie-notice.tsx -> useWords
```

- Called by: `src/app/page.tsx` (all widgets except `MissingPage`, `LostPage` and the hooks), `src/app/not-found.tsx` (`MissingPage`), `src/app/error.tsx`, `src/app/global-error.tsx` (`LostPage`, `useWords`) and `src/components/legal/cookie-notice.tsx` (`useWords`).
- It calls: `/api/site/status` (NetworkStatus), `/api/site/numbers` (StatStrip), `/api/site` (`useSite`), `useRegions` from `src/lib/use-regions.ts` (ServerBrowser, NetworkStatus), `getCurrentUser` from `src/lib/auth` (StartLink), `src/lib/hero.ts` (the scenes behind the headline), `src/lib/site-data.ts` (code samples), `src/lib/billing` and `src/lib/plans.ts` (prices and plans), `src/lib/i18n` (dictionaries), and static models and pictures under `public/`.

## Files

| File | What it holds | Details |
|---|---|---|
| `code-tabs.tsx` | Tabbed code window (samples from `codeSamples`) | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitecode-tabstsx--tabbed-code-window-for-the-landing-page) |
| `connection-lanes.tsx` | Canvas animation of connection modes, packets and a net graph | [part-1.md](part-1.md#ansekaifrontendsrccomponentssiteconnection-lanestsx--canvas-animation-that-explains-connection-modes) |
| `engine-strip.tsx` | Strip of game engine names under the hero | [part-1.md](part-1.md#ansekaifrontendsrccomponentssiteengine-striptsx--strip-of-game-engines-under-the-hero) |
| `faq.tsx` | Accordion of questions and answers | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitefaqtsx--accordion-of-questions) |
| `game-marquee.tsx` | Endless scrolling list of game names | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitegame-marqueetsx--endless-scrolling-list-of-game-names) |
| `gauge.tsx` | Racing dial that climbs when visible | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitegaugetsx--racing-dial-that-climbs-when-visible) |
| `hero-scene.tsx` | The scene behind the headline: a picture, then its video | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitehero-scenetsx-the-picture-and-the-video-behind-the-headline) |
| `kumi-preview.tsx` | Drawn Kumi node graph (cards, wires, pins) | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitekumi-previewtsx--a-drawn-kumi-graph-inside-an-editor-window) |
| `kumi-tour.tsx` | Tabbed tour that drives KumiPreview through `data-kumi-step` | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitekumi-tourtsx--tabbed-tour-that-drives-kumipreview) |
| `lost-page.tsx` | Shared layout for 404, error and global error | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitelost-pagetsx--shared-layout-for-404-error-and-global-error-pages) |
| `jam-cards.tsx` | The game jams of the landing as strips that open | [frontend-jams](../frontend-jams/part-1.md#the-strips-on-the-landing) |
| `missing-page.tsx` | The 404 page: `LostPage` with the words and the docs address the browser asked for | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitemissing-pagetsx-the-404-page-in-the-language-of-the-site) |
| `network-status.tsx` | Ping bars and per-day uptime strip from `/api/site/status` | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitenetwork-statustsx--live-ping-bars-and-a-per-day-uptime-strip) |
| `physics-2d.tsx` | Rainy street with Box2D (wasm) physics on a canvas | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitephysics-2dtsx--rainy-night-street-simulated-with-box2d) |
| `physics-3d.tsx` | 3D tavern with Jolt (wasm) physics, coins and gems into a chest | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitephysics-3dtsx--a-3d-pirate-tavern-where-coins-and-gems-fall-into-a-chest-using-real-jolt-physics) |
| `pricing-plans.tsx` | Plan cards with Paddle prices and month/year switch | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitepricing-planstsx--the-plan-cards-of-the-landing-with-paddle-prices) |
| `rewind-shot.tsx` | Pixel art killcam that explains room rewind | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiterewind-shottsx--a-pixel-art-killcam-showing-how-a-room-rewinds-time-to-check-a-hit) |
| `save-slots.tsx` | Save-slot cards showing the file store | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitesave-slotstsx--a-game-load-screen-showing-files-kept-in-the-store-as-save-slots) |
| `server-browser.tsx` | Region list with pings measured in the browser | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteserver-browsertsx--a-multiplayer-menu-style-region-list-with-pings-measured-from-the-visitors-browser) |
| `remember-link.tsx` | Looks at the address the site was opened with, so the label of a link isn't lost with the first click. Draws nothing | [`came-from.ts`](../frontend-lib/part-2.md#frontendsrclibcame-fromts--which-link-somebody-came-with) |
| `start-link.tsx` | Start button that becomes open-dashboard when signed in | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestart-linktsx--the-start-button-that-becomes-open-dashboard-for-signed-in-people) |
| `stat-strip.tsx` | Four live numbers from `/api/site/numbers` | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestat-striptsx--the-four-live-numbers-of-the-landing-online-matches-games-uptime) |
| `stories.tsx` | Customer quote cards | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestoriestsx--the-customer-quote-cards) |
| `use-language.ts` | `useSite()` and `useWords()`, hooks that fetch the language and the docs address of the site | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteuse-languagets--a-hook-for-client-pages-that-need-the-sites-words) |
| `world-layers.tsx` | A race track and the shapes a room checks it with, the card of Worlds | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteworld-layerstsx--a-level-twice-as-players-see-it-and-as-the-shapes-a-room-checks) |

CSS modules (one per widget, same name plus `.module.css`): `code-tabs`, `connection-lanes`, `engine-strip`, `faq`, `game-marquee`, `gauge`, `hero-scene`, `kumi-preview`, `kumi-tour`, `lost-page`, `network-status`, `physics-scenes` (shared by physics-2d and physics-3d), `pricing-plans`, `rewind-shot`, `save-slots`, `server-browser`, `stat-strip`, `stories`, `world-layers`. Each only styles its widget. `physics-scenes.module.css` is shared by the two physics scenes.

## Key concepts

- Presentational widget: gets text and data from the page, holds no business logic.
- Reveal-on-view: animated widgets use `IntersectionObserver` so they run only while on screen, `ResizeObserver` for size, and `prefers-reduced-motion` for a still picture. Effects always clean up.
- Wasm physics: Box2D (2D) and Jolt (3D) run as WebAssembly in the browser; their objects must be freed by hand.
- Admin words: the site owner writes the landing text in the admin panel; it arrives as `LandingContent`.
- Static page rule: `StartLink` wraps an async server component in `Suspense` so the page stays static.

## Reading order for a newcomer

1. [part-1.md](part-1.md): "What this part is" and "How it works from start to finish".
2. Small widgets: `faq`, `game-marquee`, `engine-strip`, `gauge`, `stories`, `hero-scene`.
3. [part-2.md](part-2.md): `start-link`, `use-language`, `stat-strip`, `pricing-plans`.
4. Canvas scenes: `connection-lanes`, `rewind-shot`, then `physics-2d` and `physics-3d`, then `world-layers`.
5. Read "Things that bite" and "How to change it" at the end of each part.
6. Then the architecture: [ARCHITECTURE.md](../../../frontend/src/components/site/ARCHITECTURE.md).

Turkish version: [../../tr/frontend-components-site/README.md](../../tr/frontend-components-site/README.md).
