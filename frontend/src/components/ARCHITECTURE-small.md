# ARCHITECTURE: small components (billing, legal, motion, pages, ui, world)

Details per symbol: [part-1.md](../../../guide/en/frontend-components-small/part-1.md). Index: [README](../../../guide/en/frontend-components-small/README.md). Turkish: [ARCHITECTURE-small.tr.md](ARCHITECTURE-small.tr.md).

## Parts and how they talk

Six folders under `frontend/src/components`. They do not import each other much. The only links are: `SideMenu` uses `Arrow`; `Select` sets `data-lenis-prevent` so `SmoothScroll` leaves its wheel alone; `ColorPicker` counts with `lib/color` and opens beside the nearest `data-panel` around its button; `IrisTransition` and `irisNavigate` talk by a window event; `ScrollWorld` passes a ref to `ParticleStage`, which calls `buildField`; `Article` uses `Slider`, `Fold` and `PageLinks`.

```
app/layout.tsx -> CookieNotice, IrisTransition, SmoothScroll
dashboard/layout -> ReturnAfterSignIn
landing page -> ScrollWorld -> ParticleStage -> buildField (particle-field.ts)
              -> Reveal, TiltCard
terms/privacy/refunds -> LegalPage, legalMetadata
engines|compare|guides/[slug] -> Article, articleMetadata, articleSlugs -> lib/pages (list, content, worlds)
                                 Article -> Slider, Fold, PageLinks
landing foot -> PageLinks
login, checkout, balance -> LegalLinks
account + game settings -> SpendLimit
many pages -> ui/*
players, saved data, deploy keys without anything in them -> Empty
```

## Data flows

Iris page change:

```
click <a href="/x"> -> IrisTransition click handler
  -> leave(): ink grows (closeMs 480) -> router.push(href)
  -> pathname changes -> second effect: ink drains (openMs 560)
irisNavigate("/x") -> window event "ansekai:iris" -> request handler
  -> leave() -> router.replace + router.refresh
safety: stuckMs 8000 clears the ink if the page never arrives
```

Globe:

```
scroll/resize -> ScrollWorld.measure -> progress ref (0..1), --dark var, stop state
progress ref -> ParticleStage.draw (each frame) -> uniforms uFall/uDisk/uGlobe/uTurn
              -> GPU vertex shader morphs rain -> disk -> globe
```

Spending limit:

```
input or quick amount -> save(cents) -> POST /api/billing/limit | /game-limit
  -> body.overage replaces local state | error code -> message
Try again (overage.unpaid > overage.takenBack) -> retry() -> POST /api/billing/retry -> body.overage
```

Engine page, comparison or guide (`pages/article.tsx`, a server component that runs only in the build):

```
lib/pages: list + content + world (pictures and colors)
  -> header | wide picture with the headline | answer
  -> Choices ("Choose ... when")  -> Slider with the picture of every side + a sheet for each
  -> Part for every other section -> Piece (text, list, steps, table, code), the closer picture above the one it names
  -> questions | related pages | Fold with the sources | PageLinks
  -> JSON-LD with the same questions
browser: Slider (cuts in percent) and Fold (height), everything else is plain HTML
```

Legal page: server component, reads `getSite()`, `siteOrigin()`, `legalText(...)` from `lib`.

## State and where it lives

- Memory only (React state, refs): `SpendLimit` (`overage`, `text`, `pending`, `message`), `Select` (`open`, `active`, `place`), `ColorPicker` (`open`, `place`, `hsv`, `typed`; the color itself is with the caller), `Reveal` (`visible`), `ScrollWorld` (`stop`, progress ref), `IrisTransition` refs (`closed`, `stuck`, `pointer`), `Slider` (`cuts`, refs `held` and `touched`), `Fold` (the running animation, `data-closing` on the element).
- Browser storage: `localStorage` key `ansekai-cookie-notice` (cookie notice seen). `lib/return-to` keeps the saved return address (key `ansekai-return`); `ReturnAfterSignIn` consumes it.
- Database: none here. The spending limit is stored by the backend behind the billing routes.
- Files: none.
- GPU: the globe buffers and renderer, freed in `ParticleStage` `stop`.

## Threads and locks

Single browser thread, no locks. Timers (`setTimeout` in iris and cookie notice), `requestAnimationFrame` loops (SmoothScroll, ParticleStage, the first swing of Slider), observers (`IntersectionObserver`, `ResizeObserver`, and a `MutationObserver` in SmoothScroll). Every effect cleans its timer, frame, listener or observer on unmount. The legal page runs on the Node server and awaits `getSite()` and `siteOrigin()` in parallel.

## Failure and recovery

- `SpendLimit`: bad input shows `invalid_limit`; server errors map through `problems`; network failure shows a connection message; `pending` always ends false.
- `CookieNotice`: blocked `localStorage` is caught; the notice just shows again next visit.
- `IrisTransition`: the `stuckMs` timer prevents a black screen.
- `ParticleStage`: no WebGL means no globe, the page still works.
- `ColorPicker`: a browser without an eye dropper gets no button for it. A code that is no color yet changes nothing.
- Pages of `lib/pages`: the whole text is there without scripts. `Slider` then shows equal parts of its pictures, `Fold` is a plain `details`.
- A page without content or without a world stops the build.
- `Reveal`, motion pieces: reduced motion shows the final state.
- `LegalPage`: returns not found on a node.
- `ConfirmDialog` does not reopen if kept mounted (unclear if any caller does this).

## Security boundaries

- `SpendLimit` client checks are comfort only; the server decides the real limit.
- `AppMark` uses `dangerouslySetInnerHTML` only with constant SVG from `lib/known-apps`; a program-supplied `logo` goes in a plain `<img>` with `referrerPolicy="no-referrer"`.
- `Article` puts its texts in the page with `dangerouslySetInnerHTML` through `renderInline`: they are constants of the repository, raw HTML in them is shown as text. Never give it words of an admin or a visitor.
- `LegalLinks` opens links with `target="_blank"` and `rel="noopener"`; only known tokens become links.
- `IrisTransition` ignores links not starting with `/` and `/api` links.
- `ReturnAfterSignIn` navigates to the address from `takeReturn()` (the validation lives in `lib/return-to`; unclear here).

## Performance limits

- The globe has 110000 points, built only when the section is one screen away (`rootMargin: "100% 0px"`); pixel ratio capped at 1.75; the frame loop pauses off screen.
- `TiltCard` writes CSS variables, no React re-render per move.
- `ScrollWorld` uses a ref for progress, state only when the stop changes.
- `Select` and `ColorPicker` render their list and their panel through a portal into `document.body`, `Select` inside an open `<dialog>` into that.
- The pages of `lib/pages` cost no work of the server but the question of the proxy. Their wide picture comes in three sizes, the one that fits is asked for with high priority; the closer ones go through the optimizer of Next and load when they come near.

## Tests

No test file covers these components. The frontend `npm test` runs only tests of `src/lib` and a look through the admin side. The billing routes behind `SpendLimit` are exercised in `backend/tests/e2e/billing.py` (`/limit`, `/game-limit`, `/retry`). Components are checked by lint and by hand.

## How to add or change

1. New quick limit: `kAccountSteps` or `kGameSteps` in `billing/spend-limit.tsx` (cents).
2. New menu icon: add to `icons` in `ui/side-menu.tsx`, use as `icon` in `game-menu.tsx` or `admin-panel.tsx`.
3. New legal document: `LegalDocument`, `legalPaths` and text in `lib/legal`; `names` in `legal/legal-page.tsx`; token in `legal/legal-links.tsx`; new `app/<name>/page.tsx`.
4. New known app mark: add to `apps` in `lib/known-apps.ts`.
5. Globe: shapes and colors in `buildField` and shaders; timing in `ParticleStage.draw` (`ramp`) and `cuts` in `scroll-world.tsx`; keep stops = `cuts.length + 1`.
6. Engine page, comparison or guide: only content and a world, see [lib](../lib/ARCHITECTURE.md). A new kind of block goes into `Block` in `lib/pages/types.ts` and `Piece` in `pages/article.tsx`.
7. The foot of the site: `PageLinks`. New pages of the list stand there by themselves.
8. Iris speed: `closeMs`, `openMs` and the CSS durations together.
9. New motion code: respect `prefers-reduced-motion`. Add a new control: a `.tsx` plus `.module.css` in `ui`, with an `aria` role.
10. A list that can be empty: `Empty` with an icon, what comes there and the next step. The `action` is a plain button or link, its look comes from `empty.module.css`.
