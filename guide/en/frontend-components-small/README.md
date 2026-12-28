# frontend-components-small: index

## What this module is

Ansekai is the game backend platform of this repository. Its web site and its panel (the dashboard where a game owner manages a game) are a Next.js and React app in `Ansekai/frontend`. This module is six small component folders under `Ansekai/frontend/src/components`:

- `billing`: one card that shows and edits the spending limit.
- `legal`: the cookie notice, links to legal documents, and the shared legal page.
- `motion`: page transition, reveal on scroll, smooth scroll, tilt card.
- `pages`: the template of the engine pages, comparisons and guides, with the slider and the fold it uses, and the foot of the site.
- `ui`: small reusable controls (arrow, checkbox, color picker, select, switch, dialog, menu, a place with nothing in it...).
- `world`: the 3D particle globe on the landing page.

They are not one feature. They are small shared pieces that bigger pages use. Each folder is its own section in the part file.

## Where it sits

```
app/layout.tsx          mounts CookieNotice, IrisTransition, SmoothScroll
app/dashboard/layout    mounts ReturnAfterSignIn
app/page.tsx (landing)  uses ScrollWorld, Reveal, TiltCard, PageLinks
app/terms|privacy|refunds  call LegalPage + legalMetadata
app/engines|compare|guides  call Article + articleMetadata
account + game settings pages  use SpendLimit
dashboard pages, admin panel   use ui/* controls
        |
        v
this module  --calls-->  lib/billing, lib/legal, lib/site, lib/return-to,
                         lib/known-apps, lib/pages, lib/markdown, lib/i18n,
                         lib/color, components/site/use-language,
                         POST /api/billing/limit and /api/billing/game-limit
```

Callers are pages and bigger components. This module calls a few `lib` helpers, the browser (`localStorage`, `IntersectionObserver`, WebGL), the `three` and `lenis` libraries, and two billing API routes.

## File to part map

All details are in [part-1.md](part-1.md).

| File | What it holds | Link |
|---|---|---|
| `billing/spend-limit.tsx` | `SpendLimit`, `kAccountSteps`, `kGameSteps`, `problems`, `save`, `retry` | [billing](part-1.md#billing) |
| `billing/spend-limit.module.css` | card, badge, usage bar styles | [billing](part-1.md#billing) |
| `legal/cookie-notice.tsx` | `CookieNotice`, `Notice`, `seenKey`, `close` | [legal](part-1.md#legal) |
| `legal/legal-links.tsx` | `LegalLinks` | [legal](part-1.md#legal) |
| `legal/legal-page.tsx` | `LegalPage`, `legalMetadata`, `names`, `updated` | [legal](part-1.md#legal) |
| `legal/*.module.css` | notice bar and legal page styles | [legal](part-1.md#legal) |
| `motion/iris-navigate.ts` | `irisNavigate`, `irisEvent`, `IrisRequest` | [motion](part-1.md#motion) |
| `motion/iris-transition.tsx` | `IrisTransition`, timings | [motion](part-1.md#motion) |
| `motion/return-after-sign-in.tsx` | `ReturnAfterSignIn` | [motion](part-1.md#motion) |
| `motion/reveal.tsx` | `Reveal` | [motion](part-1.md#motion) |
| `motion/smooth-scroll.tsx` | `SmoothScroll` | [motion](part-1.md#motion) |
| `motion/tilt-card.tsx` | `TiltCard`, `maxDegrees` | [motion](part-1.md#motion) |
| `motion/*.module.css` | iris, reveal, tilt styles | [motion](part-1.md#motion) |
| `pages/article.tsx` | `Article`, `articleMetadata`, `articleSlugs`, `Choices`, `Part`, `Piece`, `Table`, `StructuredData` | [pages](part-1.md#pages) |
| `pages/slider.tsx` | `Slider`: pictures of two or three sides with handles between them | [pages](part-1.md#pages) |
| `pages/fold.tsx` | `Fold`: a `details` that opens with a movement | [pages](part-1.md#pages) |
| `pages/page-links.tsx` | `PageLinks`: the foot of the landing and of these pages | [pages](part-1.md#pages) |
| `pages/*.module.css` | the page, the slider, the fold and the foot | [pages](part-1.md#pages) |
| `ui/app-mark.tsx` | `AppMark` | [ui](part-1.md#ui) |
| `ui/arrow.tsx`, `ui/more-icon.tsx` | `Arrow`, `MoreIcon` | [ui](part-1.md#ui) |
| `ui/check.tsx` | `Check` | [ui](part-1.md#ui) |
| `ui/color-picker.tsx` | `ColorPicker`: a color field, the hue, the code and the colors that are used already | [ui](part-1.md#ui) |
| `ui/confirm-dialog.tsx` | `ConfirmDialog` | [ui](part-1.md#ui) |
| `ui/empty.tsx` | `Empty`: a place with nothing in it yet, with the next step | [ui](part-1.md#ui) |
| `ui/segmented.tsx` | `Segmented` | [ui](part-1.md#ui) |
| `ui/select.tsx` | `Select`, `listHeight` | [ui](part-1.md#ui) |
| `ui/side-menu.tsx` | `SideMenu`, `icons`, `MenuLink` | [ui](part-1.md#ui) |
| `ui/switch.tsx` | `SwitchRow` | [ui](part-1.md#ui) |
| `ui/*.module.css` | one style file per control | [ui](part-1.md#ui) |
| `world/particle-field.ts` | `buildField`, shaders, colors, `terrain` | [world](part-1.md#world) |
| `world/particle-stage.tsx` | `ParticleStage` (WebGL canvas, frame loop) | [world](part-1.md#world) |
| `world/scroll-world.tsx` | `ScrollWorld`, `cuts`, `clamp` | [world](part-1.md#world) |
| `world/*.module.css` | stage and scroll track styles | [world](part-1.md#world) |

Also: [constants table](part-1.md#settings-constants-and-limits), [pitfalls](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). Architecture: [ARCHITECTURE-small.md](../../../frontend/src/components/ARCHITECTURE-small.md).

## Key concepts

- Component: a function that returns what to draw. `"use client"` files run in the browser.
- CSS Module: `*.module.css`, class names are unique per file.
- Overage: use above what the plan includes, allowed only up to a limit the owner sets. Money is in cents.
- Iris: the ink circle that covers the screen while the page changes.
- Reduced motion: the user setting `prefers-reduced-motion`; the motion pieces respect it.
- Node vs main: a node serves players and has no site, so `LegalPage` returns not found there.
- World of a page: the pictures and colors of an engine page, a comparison or a guide, from `lib/pages/worlds.ts`.
- Shader: a small program on the graphics card; the globe morphs on the GPU.

## Reading order for a newcomer

1. The intro and flow diagrams at the top of [part-1.md](part-1.md).
2. `ui`: the easiest pieces.
3. `motion`: iris, reveal, scroll.
4. `legal` and `billing`: pieces that talk to the server or site setup.
5. `pages`: `page-links.tsx`, then `article.tsx` with `lib/pages` beside it.
6. `world`: the hardest, last.
7. Then [ARCHITECTURE-small.md](../../../frontend/src/components/ARCHITECTURE-small.md).

Turkish version: [../../tr/frontend-components-small/README.md](../../tr/frontend-components-small/README.md).
