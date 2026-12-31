# frontend-components-small — part 1: billing, legal, motion, pages, ui and world components

## What this part is

Ansekai is the game backend platform in this repository. Its web site and panel (the dashboard where a game owner manages a game) are written in Next.js and React, in `Ansekai/frontend`. This part covers six small component folders under `Ansekai/frontend/src/components`: `billing` (the spending limit card), `legal` (cookie notice, legal links, legal pages), `motion` (page transition, reveal, smooth scroll, tilt card), `pages` (the template of the engine pages, comparisons and guides, and the foot of the site), `ui` (small reusable controls) and `world` (the 3D particle globe on the landing page).

Each folder is its own section below. They are not one feature. They are the small shared pieces that bigger pages use. Almost every file is a React component. A component is a function that returns what to draw. Files that start with `"use client"` run in the browser. Files without it run on the server (Next.js "server components"), or can run in both.

Style files are CSS Modules (`*.module.css`). A CSS Module gives each class a unique name so styles do not leak between components. Components import them as `styles` and use `styles.card`. The CSS files use theme variables such as `--card`, `--page`, `--ink`, `--ink-soft`, `--brand`, `--line`, `--display`, `--ease-out`, defined elsewhere in the global styles.

## How it works from start to finish

Most pieces are independent. The only chains worth knowing are these.

Page change with the iris effect:

```
click on <a href="/x">  --> IrisTransition.click handler
   --> leave(): ink circle grows from the click point (closeMs)
   --> router.push(href)  (Next.js changes the page under the ink)
   --> pathname changes --> second effect: ink drains (openMs)

code calls irisNavigate("/x") --> window event "ansekai:iris"
   --> IrisTransition.request handler --> leave() --> router.replace + router.refresh
```

Landing globe:

```
ScrollWorld (measures scroll, writes progress ref 0..1, picks the stop text)
   --> ParticleStage (WebGL scene, reads progress ref each frame)
         --> buildField() in particle-field.ts (110000 points + GLSL shaders)
```

Spending limit:

```
SpendLimit (initial Overage from the server page)
   --> user types or clicks a quick amount --> save(cents)
   --> POST /api/billing/limit  (account)  or /api/billing/game-limit (one game)
   --> response.overage replaces local state
```

Legal pages: `app/terms`, `app/privacy`, `app/refunds` pages call `LegalPage` and `legalMetadata`, which read text from `lib/legal` and the site setup from `lib/site`.

Engine pages, comparisons and guides: the pages in `app/engines`, `app/compare` and `app/guides` call `Article`, `articleMetadata` and `articleSlugs`, which read `lib/pages`. This happens once, in the build. In the browser only `Slider` and `Fold` run.

## Files

## billing

### `Ansekai/frontend/src/components/billing/spend-limit.tsx` — the spending limit card for an account or one game

"Overage" here means use above what the plan includes. A paid plan gives a monthly credit. Above that credit the account may keep using things, but only up to a limit the owner sets. This component shows the numbers and lets the owner change the limit. It is used on the account page (`app/dashboard/account/page.tsx`, no `gameId`) and on a game's settings page (`app/dashboard/games/[gameId]/settings/page.tsx`, with `gameId`). With a `gameId` it edits that game's own limit, which must fit inside what the account leaves.

#### `kAccountSteps`
Quick amount buttons for the account, in cents: 0, 1000, 2500, 5000, 10000 (Off, $10, $25, $50, $100). 0 means Off.

#### `kGameSteps`
Quick amounts for one game, in cents: 0, 500, 1000, 2500. They are filtered so none is above what the account leaves.

#### `problems`
A map from error code to a user message. `limit_below_games` ("lower their limits first") and `invalid_limit` ("Type an amount in dollars, up to $100,000") are for `save`, `rate_limited` ("wait an hour") and `not_subscribed` ("pick a plan first") for `retry`. The code `limit_above_account` is not in this map because its message needs a number, so `save` builds it by hand.

#### `SpendLimit({ initial, gameId })`
Parameters: `initial` is an `Overage` object (type in `lib/billing.ts`: `credit`, `used`, `overage`, `reached`, `limit`, `gamesLimit`, `chargeable`, `byBalance`, `unpaid`, `takenBack`, `asking`, `games[]`, all money in cents). `gameId` is optional. Returns the card, or `null` if a `gameId` is given but not found in `overage.games`.

State: `overage` (a local copy, replaced after every successful save or retry), `text` (what is in the input, in dollars, starts as `current / 100`), `pending` (a save or a retry is running), `message` (a note or error line).

Derived values:
- `game`: the entry for `gameId`, if any.
- `current`: the limit being edited (the game's or the account's).
- `left`: for a game, `max(account limit - (gamesLimit - game.limit), 0)`. That is what the account allows minus what the other games already hold. For the account it is just the account limit.
- `steps`: the quick amounts, filtered for a game to those `<= left`.
- `typed`: `centsOf(text)`, the input in cents, or `null` if invalid.
- `state`: `locked` when `!chargeable` (no paid subscription), else `reached` if the limit is reached, else `off` when `current === 0`, else `on`. `stateText` is the badge text ("Needs a subscription", "Limit reached", "Off", "On"), and the badge gets `data-state` for the CSS color.

Hooks note: all `useState` calls happen before the early `return null`, which keeps the hook order stable.

Bar math: `scale = max(credit + limit, used, 1)`; `included = min(used, credit)`; `above = max(used - credit, 0)`. The bar has two fills (included, above the plan) and a thin marker at the credit position. It has `role="meter"` for screen readers. The usage block is only drawn for the account, not for a game.

When `overage.takenBack` is above 0, a notice says how much went back through the bank and that games stop at what the plan includes until the bank gives it back. It has no button, a card can't pay that. When more than that is unpaid (`unpaid > takenBack`), a second notice says how much use above the plan isn't paid, with a link to `/dashboard/plans` to check the card and a **Try again** button that calls `retry`.

When `overage.reached` is true and nothing is unpaid, an alert says plugins, loops, rooms, the Realtime Database, the cache and file downloads wait until next month or a higher limit, while sign in and Player Data continue. (Plugin, loop, room: Ansekai server features; Realtime Database: a per-game data store.)

The form submits through `save(typed)`. The save button is disabled while pending, when not chargeable, or when `typed === current`. The input is disabled when not chargeable. Quick amount buttons call `save(cents)` directly. For a game, an extra "All X" button appears when `left > 0` and `left` is not already one of the steps.

The footer line shows `message` if set, else a help text depending on state: `byBalance` (no subscription: what goes above the plan is paid from the balance, up to where it stops, link to `/dashboard/balance`), not chargeable (link to `/dashboard/plans`), game (shows account limit and what is open, link to `/dashboard/account`), or the account note ("charged each week once it passes $1"). A list of games with their limits, each linking to `/dashboard/games/<id>/settings`, appears for the account when there are games.

#### `save(cents)` (inner function)
If `cents` is `null` (invalid input) it shows the `invalid_limit` problem and stops. Otherwise it sets the input text, sets pending, clears the message, then POSTs JSON to `/api/billing/game-limit` with `{ gameId, cents }` or to `/api/billing/limit` with `{ cents }`. On `response.ok` with `body.overage` it replaces state and shows "Saved.". On error `limit_above_account` it says how much the account leaves (`body.left`). Other errors use `problems`, or "Couldn't save that. Try again.". A network failure shows "Can't reach the server. Check your connection.". Always ends with pending false. Side effect: one network call to the backend, which stores the limit. The server is the real judge; the client checks are only for comfort.

#### `retry()` (inner function)
The card works again, so what it refused is charged once more. Sets pending, clears the message and POSTs `{}` to `/api/billing/retry`. On success it replaces `overage` with the answer and reads it: `asking` shows "Paddle didn't answer yet. We look again in ten minutes, you don't need to do anything."; `unpaid > takenBack` shows "The card refused it again."; else it is paid, "Paid, use above the plan goes on.", or "Paid, only the payment your bank took back is open now." while `takenBack` is above 0. Other errors use `problems`, or "Couldn't try that. Try again.". A network failure is told like in `save`.

### `Ansekai/frontend/src/components/billing/spend-limit.module.css`
Styles the spending limit card: header and state badge colors, the usage bar with its two fills and credit marker, legend, the editor form and quick amount buttons, notices, and the games list.

## legal

### `Ansekai/frontend/src/components/legal/cookie-notice.tsx` — a one-time cookie notice

#### `seenKey`
`"ansekai-cookie-notice"`, the `localStorage` key that remembers the notice was closed.

#### `CookieNotice()`
Takes no props. It only decides whether the notice opens, `Notice` below draws it. It only tells, it does not ask: the site sets only the cookies needed for sign in. Mounted once in `app/layout.tsx`.

An effect reads `localStorage` (inside try/catch, because storage can be blocked). If not seen, it opens the notice after 1200 ms so it does not disturb the first paint. If seen, the same timer runs with delay 0 and sets `open` false (so it stays closed). The timer is cleared on unmount. Renders `null` when closed.

#### `close()`
Hides the notice and stores `"1"` under `seenKey` (try/catch). If storage is blocked, it will show again on the next visit.

#### `Notice({ onClose })` (private)
A `div` with `role="region"`, the text, a link to `/privacy` and an OK button that calls `onClose`. The words come from `useWords().cookies` (`text`, `more`, `ok`), so it follows the site language. It is a component of its own because `useWords` asks the server: a browser that has closed the notice never draws it and never asks.

### `Ansekai/frontend/src/components/legal/cookie-notice.module.css`
Styles the `.notice` bar of the cookie notice.

### `Ansekai/frontend/src/components/legal/legal-links.tsx` — turns `{terms}`, `{privacy}`, `{refunds}` in a sentence into links

#### `LegalLinks({ text, names })`
`text` is a sentence such as "I accept the {terms} and {privacy}". `names` maps each `LegalDocument` (`terms`, `privacy`, `refunds`) to the link label. It splits the text with a regex that keeps the tokens, and for each token that is a known key in `legalPaths` (from `lib/legal`) it renders an `<a>` with `target="_blank"` and `rel="noopener"`, so a form the user is filling is not lost. Other parts become plain text in `Fragment`s. Returns a fragment. Used in `app/login/auth-form.tsx`, `app/dashboard/plans/checkout/checkout-form.tsx` and `app/dashboard/balance/balance-view.tsx`.
Edge: a part that starts with `{` but is not a known key (for example `{foo}`) is shown as text. `document in legalPaths` is the check.

### `Ansekai/frontend/src/components/legal/legal-page.tsx` — the shared legal page (server component)

#### `names`
Display names of the three documents in `en` and `tr`.

#### `updated`
The words "Last updated" in `en` and `tr`.

#### `legalMetadata(document, asked?)`
Async. Builds the Next.js `Metadata` for a legal page: title `"<name> · Ansekai"`, description from the page lead, canonical link, language alternates (including `x-default`) and Open Graph data. The language is `asked` if it is `"en"` or `"tr"`, else the site language (`getSite()`). It reads `getSite()` and `siteOrigin()` in parallel. Text comes from `legalText(language, document, site.legal ?? {}, host)`. The `?lang=` suffix is added to the canonical only when the language differs from the site default. Called from the `generateMetadata` of the terms, privacy and refunds pages.

#### `LegalPage({ document, asked? })`
Async server component. Calls `notFound()` when `site.role === "node"` (a node is a server that serves players and has no site; "role" tells whether this machine is main or node). Picks the language like above, gets the host from `siteOrigin()`, makes the text with `legalText`, and formats the `legalVersion` date (a constant in `lib/legal`) in the language, with `timeZone: "UTC"` so the day does not shift. Renders a header with logo and an English/Türkçe switch (links with `?lang=`), the article (title, last updated, lead, sections with paragraphs), and a nav to the other two documents. `aria-current="page"` marks the current language and document. Who the seller is comes from the admin setup (`site.legal`).

### `Ansekai/frontend/src/components/legal/legal-page.module.css`
Styles the legal page: page, header, language switch, main, article card, updated line, lead, and the other-documents nav.

## motion

### `Ansekai/frontend/src/components/motion/iris-navigate.ts` — ask the iris to change the page from code

#### `irisEvent`
`"ansekai:iris"`, the name of the window event.

#### `IrisRequest`
Type `{ href: string }`, the event detail.

#### `irisNavigate(href)`
Dispatches a `CustomEvent` on `window`. `IrisTransition` listens and leaves the page with the ink effect, then replaces the URL and refreshes server data (so the session state, like being signed in, is reloaded). Called from `app/dashboard/sign-out-button.tsx` and `app/login/auth-form.tsx`. If `IrisTransition` is not mounted nothing happens (browser only; no server use).

### `Ansekai/frontend/src/components/motion/iris-transition.tsx` — the ink page transition

#### Constants
`closeMs = 480` (ink growing, then navigation starts), `openMs = 560` (ink draining), `stuckMs = 8000` (safety timeout).

#### `IrisTransition()`
Renders one fixed `div` (aria-hidden). Refs: `iris` (the div), `closed` (ink is covering), `stuck` (safety timer id), `pointer` (last pointer-down position).

First effect (depends on `router`) installs three listeners and defines:
- `leave(x, y, go)`: sizes the circle to reach the farthest screen corner from the point (`radius = ceil(hypot(across, down)) + 2`), positions it, sets `data-state="closing"`, marks `closed`, runs `go` after `closeMs`, and starts the `stuckMs` timer that clears the state if the new page never arrives, so the screen is never left black.
- `reduced()`: true when the user prefers reduced motion.
- `click` (document): finds the nearest `<a>`. It does nothing (lets the browser act) if the href does not start with `/`, starts with `/api`, the click is not a plain left click (meta, ctrl, shift), the ink is already closed, reduced motion is on, the link has `data-iris="off"` (used for tabs that change in place), or the target path equals the current path. Otherwise it calls `preventDefault` and `leave(..., () => router.push(href))`.
- `request` (window event `irisEvent`): `go` does `router.replace(href)` then `router.refresh()`. If already closed or reduced motion, it just goes. Otherwise it leaves from the last pointer position, or from the screen center if there was none.
- `press` (document `pointerdown`): remembers the pointer position.
Cleanup removes all listeners.

Second effect (depends on `pathname`): when the path changes and the ink is closed, it clears the safety timer, sets `closed` false, `data-state="opening"`, and after `openMs` removes the state if still "opening".
Edge: a link to the same path with a different query/hash is ignored (only pathname is compared). Mounted once in `app/layout.tsx`.

### `Ansekai/frontend/src/components/motion/iris-transition.module.css`
Styles `.iris`, the circle, and its closing and opening animations.

### `Ansekai/frontend/src/components/motion/return-after-sign-in.tsx`

#### `ReturnAfterSignIn()`
Renders nothing. On mount it calls `takeReturn()` from `lib/return-to` (reads and clears the saved return address, key `ansekai-return`) and, if there is one, does `window.location.replace(back)`. Purpose: a program that was waiting on its OAuth consent page (the `/connect` page) gets its user back after a Google sign in, which ends on the panel. Mounted in `app/dashboard/layout.tsx`. `replace` keeps the panel out of the back history.

### `Ansekai/frontend/src/components/motion/reveal.tsx`

#### `RevealProps`
`children`, optional `className`, optional `delay` (ms).

#### `Reveal({ children, className, delay })`
Wraps content in a `div` that rises into place the first time it enters the screen. Uses an `IntersectionObserver` with `rootMargin: "0px 0px -8% 0px"` (counts as visible slightly before the bottom edge). On first intersection it sets `visible` true and disconnects, so it plays once. `delay` becomes `transitionDelay`. Used in `app/page.tsx` and `components/site/pricing-plans.tsx`. Edge: content stays in the hidden state until JS runs (with reduced motion the CSS shows it at once, with no transition).

### `Ansekai/frontend/src/components/motion/reveal.module.css`
Styles `.reveal` (hidden, shifted) and `.visible` (in place).

### `Ansekai/frontend/src/components/motion/smooth-scroll.tsx`

#### `SmoothScroll()`
Renders nothing. Uses the `lenis` library to turn wheel steps into soft movement. Skips everything for reduced motion. Options: `lerp: 0.085`, `anchors: { offset: -90 }` (section links glide and stop 90px above, for the sticky header), `allowNestedScroll: true` (a code block or editor that scrolls on its own takes the wheel first; elements can also opt out with `data-lenis-prevent`, as `Select` does). It drives Lenis with a `requestAnimationFrame` loop and cleans up with `cancelAnimationFrame` and `destroy`. A second effect on `pathname` calls `resize()` and `scrollTo(0, { immediate: true, force: true })` so a new page starts at the top. When the address names a section, like `/#pricing`, it goes to that section instead, `sectionOffset` (-90) under the top. The landing streams in after the path changed, so a `MutationObserver` waits for the section, five seconds at most; a page that Next keeps hidden doesn't count. Without Lenis (reduced motion) `scrollIntoView` does it. Mounted once in `app/layout.tsx`.

### `Ansekai/frontend/src/components/motion/tilt-card.tsx`

#### `maxDegrees`
`7`. The tilt is `(0.5 - y) * 14` degrees on one axis and `(x - 0.5) * 14` on the other, so at an edge it is at most 7 degrees.

#### `TiltCard({ children, className })`
A card that tilts like a foil trading card, with a shine that follows the pointer. It sets CSS variables `--tilt-x`, `--tilt-y`, `--shine-x`, `--shine-y`, `--shine` directly on the element (no React state, so no re-render on each move). Has a bare `data-hop` attribute (nothing in `frontend` reads it: no CSS selector or script uses it, so it looks like an unused marker). The class is `styles.card` plus the optional `className`, and a `span.shine` is added after the children. Used in `app/page.tsx`.

#### `move(event)` (inner)
Ignores touch pointers. Reads the box with `getBoundingClientRect` and sets the variables from the pointer position in 0..1.

#### `leave()` (inner)
Resets tilt to 0deg and `--shine` to 0.

### `Ansekai/frontend/src/components/motion/tilt-card.module.css`
Styles `.card` (perspective transform from the variables) and `.shine` (the moving highlight).

## pages

The engine pages, comparisons and guides (`/engines/*`, `/compare/*`, `/guides/*`). What they say is in `lib/pages`, this folder draws it. `article.tsx` runs in the build only, a visitor gets finished HTML. `page-links.tsx` is a server component too, the landing draws it with every request. `slider.tsx` and `fold.tsx` are client components: without scripts the slider stands still with its pictures, and the fold is a plain `details` element.

Every page has a place of its own, its world (`lib/pages/worlds.ts`): a wide picture on top with the headline in its sky, closer pictures further down, and colors that go through everything below.

### `Ansekai/frontend/src/components/pages/article.tsx`: the one template of these pages

#### `articleSlugs(group)`
The slugs of a group for `generateStaticParams`, from the list in `lib/pages`.

#### `articleMetadata(group, slug)`
The `<head>`: the title as it stands in the list, description, canonical, Open Graph (`article`) and Twitter card. The addresses always start with `siteAddress` (`https://ansekai.dev`), so a copy on another server names the original. There is no robots field: whether the site wants to be found isn't known in the build, the proxy says it with `X-Robots-Tag`.

#### `Article({ group, slug })`
The whole page. It puts the colors of the world into CSS variables (`--words`, `--accent`, `--accent-soft`, and `--behind`, the color under the picture, so the headline can be read before the picture is there) and draws in this order:

1. **Header**: logo, docs, prices, get started. It floats over the picture and stays on top while one scrolls.
2. **Picture and headline**: a `<picture>` with the `-phone` file for windows that are higher than wide (`max-aspect-ratio: 1/1`), the `-small` one (1280 pixels) for narrow windows and the full one (2400). It is a plain `<img>` with `fetchPriority="high"`: the files are already in their sizes, the optimizer would only add a step. On a comparison with `flags` the names of both sides stand on their shores, hidden from screen readers because the headline says them.
3. **Answer**: the two or three sentences that already answer the question, then the day of the last change. `checked` of the content adds the day on which facts and prices of others were read.
4. **Choices**: the sections with a heading like "Choose Photon when", see below. Only on pages whose world has `choices`.
5. **Sections**: all others, each a `Part`. The closer picture of the world (`view`) stands above the section it names.
6. **Questions**: a card for each question with its answer.
7. **Read on**: links to three or six related pages, each with a look into the world of that page.
8. **Sources**: a `Fold` with the number of the sources in its head.
9. **Foot**: `PageLinks`.

#### `Choices({ sections, sides })`, `isChoice(section)` (private)
`isChoice` is true for a heading of the form "Choose ... when". `Choices` puts Ansekai first and the others behind it in the order of the page. It draws one `Slider` with the closer picture of every side, and below it a sheet for each side with what speaks for it. Two sides stand beside each other, three get smaller sheets, on a narrow window they stand below each other.

#### `Part({ section })` (private)
A section with its heading on the left and its texts on the right. The first table or code window and everything after it needs room and goes over the whole width under them. When the first of these is code and there is text before it, heading and text stand left and that code right. Two tables of two columns share a row.

#### `Piece({ block, heading })` and `Table({ head, rows, label })` (private)
`Piece` draws one block: a paragraph, a list, steps with their numbers on a dotted line, a table or a code window with its language on top. A code window scrolls sideways and has a `tabIndex` so the keyboard can scroll it.

In a `Table` every row is a card of its own under the small names of the columns. A table with more than two columns is `wide`: on a phone the cells of a row stand below each other, each with the name of its column (`data-head`). The `role` attributes keep it a table for screen readers there. One with two columns is `small` and stays a table.

#### `Picture({ view, sizes, className })` (private)
A closer picture (`/worlds/<file>.webp`, 1600x898) through `next/image`, in the size the window needs.

#### `StructuredData({ page, content })` (private)
JSON-LD: `Article` for a comparison and `TechArticle` for the rest, with the wide picture of the page and the share image, `FAQPage` with the questions as the page shows them, and a `BreadcrumbList` from the landing. No ratings, there are none. `<` is escaped like on the landing.

#### `pageOf(group, slug)`, `inline(text)`, `plain(text)`, `anchor(heading)`, `dayText(day)` (private)
The entry of the list or `notFound()`, Markdown of one line to HTML (`renderInline`), the same text without Markdown for JSON-LD, the `id` of a section, and a day as "26 December 2026".

### `Ansekai/frontend/src/components/pages/slider.tsx`: the pictures of two or three sides in one frame

#### `Slider({ sides, label })`
Client component. `sides` is a list of `{ name, picture }`. All pictures lie on top of each other and each shows only its part of the frame (`clip-path` between `--from` and `--to`). Between two of them stands a handle that gives the one more room and the other less. State: `cuts`, the place of each handle in percent, at the start equal parts.

- `move(index, to)`: sets a handle. It keeps 10 percent (`least`) from its neighbours and from the edges, so no side goes away entirely.
- `take(event)`: a press anywhere on the pictures takes the handle that is closest, it follows the pointer until it is let go. Only the main button counts. A finger still scrolls the page up and down (`touch-action: pan-y`).
- `step(event, index)`: the arrow keys move a focused handle by 4 percent, Home and End as far as it goes. A handle has `role="slider"` with its value and the two names it stands between.
- The first time 60 percent of it are in sight, the handles swing a little for 1.7 seconds, so one sees that they can move. A touch ends that, and with `prefers-reduced-motion` it doesn't happen.
- The name of a side with less than 22 percent of the width is hidden, it would be cut in the middle.

### `Ansekai/frontend/src/components/pages/fold.tsx`: something long that opens and closes with a movement

#### `Fold({ id, head, children })`
Client component around a `<details>`. A click on the summary runs `turn`: it measures the height before and after and animates between the two (420 ms), the content fades in meanwhile. While it closes, the element stays `open` and has `data-closing="true"`; only at the end `open` goes away. A second click on the way turns around from where it is. With `prefers-reduced-motion`, or without scripts, the browser opens and closes it by itself. Used for the sources of a page.

### `Ansekai/frontend/src/components/pages/page-links.tsx`: the foot of the site

#### `PageLinks({ language, current, docs, pricing, legalLanguage, children })`
The foot of the landing and of every page of `lib/pages`. These have no index page, this is the way to them.

- The logo with one line about Ansekai, and four lists: the site itself (get started, docs, pricing) and one for each group of `pages`. The labels of the pages are English like the pages, everything else follows `language` (English unless it is given).
- `current` marks the page one is on (`aria-current`). `docs` is the address of the docs, empty leaves the link out. `pricing={false}` leaves out the link to `/#pricing`.
- Below them the terms, the privacy policy and the refund policy, the payment company looks for them before it sells for a site. They open in the language of the visitor, or in `legalLanguage` when it is given; the English pages give `"en"`.
- `children` is small print of the page itself, the landing puts its note and its credit there.

### `Ansekai/frontend/src/components/pages/*.module.css`
`article.module.css` styles the page, `slider.module.css` the frame with its handles, `fold.module.css` the box that opens, `page-links.module.css` the foot. One list a column, each as wide as its longest name; below 46rem two and two.

## ui

### `Ansekai/frontend/src/components/ui/app-mark.tsx`

#### `AppMark({ name, logo, size })`
The mark of a program connected over OAuth (for example an AI app). `size` is `"large"` (default) or `"small"`. Priority: (1) if `logo` is set, an `<img>` of it with `referrerPolicy="no-referrer"` and the alternative text "Logo of" and the name, a plain img (the lint rule is disabled on purpose: the address is the program's own, and Next's image optimizer would fetch any site); (2) if `knownApp(name)` (from `lib/known-apps`) matches, a colored tile with that app's built-in SVG shapes through `dangerouslySetInnerHTML`, which is safe because the shapes are constants in that file, nothing a program sent; (3) otherwise the first letter of the name uppercased, or `?` if the name is empty. Used in `app/dashboard/account/connected-apps.tsx` and `app/connect/consent-form.tsx`.

### `Ansekai/frontend/src/components/ui/app-mark.module.css`
Styles `.tile`, `.small`, `.letter`.

### `Ansekai/frontend/src/components/ui/arrow.tsx`

#### `Arrow({ to })`
An SVG arrow, `to` is `"left"` (default) or `"right"`. Takes the color and size of the surrounding text. Used for back links, pagers and next buttons, and by `SideMenu`. Icons are used instead of text arrows on purpose (project rule).

### `Ansekai/frontend/src/components/ui/arrow.module.css`
Styles `.arrow`, `.left`, `.right`.

### `Ansekai/frontend/src/components/ui/check.tsx`

#### `CheckProps`
`label`, `checked`, optional `hideLabel` (only screen readers hear the label), `onChange(checked)`.

#### `Check(props)`
A custom checkbox built as a `<button role="checkbox">` with `aria-checked`. Clicking calls `onChange(!checked)`. The class `nodrag` stops the node-canvas (the visual editor) from dragging when this is clicked. The tick is an SVG path that draws itself in CSS. Used in `app/dashboard/games/[gameId]/kumi-area.tsx`. With `hideLabel`, the label goes to `aria-label`.

### `Ansekai/frontend/src/components/ui/check.module.css`
Styles `.check` and `.box` (fill with bounce, tick draw).

### `Ansekai/frontend/src/components/ui/color-picker.tsx`

#### `ColorPickerProps`
`label`, `value` (a color like `#5b4bff`), optional `swatches` (colors that are used already), `warning` (a text below the code, for example that letters are hard to read), `onChange(color)`.

#### `EyeDropperWindow`, `width`, `height`
The type for the eye dropper some browsers have, and the size of the panel: 268 points wide and about 340 high, for the side it opens to.

#### `ColorPicker(props)`
A color picker in the look of the site. The one of the browser looks different on every machine. The button shows the color and its code. Pressing it opens a panel that is drawn with `createPortal` into `document.body`:

- a field: from left to right the color gets stronger, from below to above lighter;
- a line with the hue;
- the code, to read, copy or type. It counts as soon as it is a whole color, with or without the `#`. In a browser with an eye dropper a button beside it picks a color from the screen;
- the `warning` and the `swatches`, when there are some.

State: `open`, `place`, `hsv` and `typed` (the code while somebody types it). `onChange` is called at every move, the caller holds the color. Grey has no hue and black no strength, so the picker keeps the last hue the hand picked (`hsv`) as long as it gives the color that is shown.

- Layout effect on `open`: puts the panel beside the nearest element with `data-panel` around the button, so it covers nothing of that panel. Without room at the sides it goes below the button.
- Effect on `open`: a press outside of the button and the panel closes it. Escape closes it too, stops there and gives the focus back to the button.
- `drag(event, take)`: field and line hold the pointer (`setPointerCapture`), so the hand may leave them while it drags. The color stays at the edge then.
- `step(event, moves)`: the arrow keys move strength and light by 2 %, and the hue by 3 degrees. Both are `role="slider"`.

Used by the components and the settings of the mail editor (`inspector.tsx`, `drawers.tsx` in `app/dashboard/games/[gameId]/mail/[templateId]`). The counting with colors is in `lib/color`.

### `Ansekai/frontend/src/components/ui/color-picker.module.css`
Styles `.trigger`, `.panel`, `.field`, `.hue`, `.code`, `.warning`, `.swatches` (seven in a row). With less motion wanted the panel opens at once.

### `Ansekai/frontend/src/components/ui/confirm-dialog.tsx`

#### `ConfirmDialogProps`
`title`, optional `subject` (what will go, own line), `text`, `points` (what happens then, one line each above the text), `calm` (it can be taken back any time, so its button isn't red), `action` (confirm button words), `pending`, `cancel` (default "Cancel"), `waiting` (default "One moment..."), `onConfirm`, `onClose`.

#### `ConfirmDialog(props)`
Asks before something that cannot be undone or that others feel. It uses the native `<dialog>`: an effect calls `showModal()` on mount, so the parent shows it by rendering it and drops it from the tree when closed. `onClose` fires on the native close event (Escape, or Cancel's `modal.close()`). Cancel has `autoFocus` so Enter never confirms by accident. Both buttons are disabled while `pending`; the confirm button then shows `waiting`. `useId` links the title to `aria-labelledby`. Confirm does not close the dialog itself; the parent decides after its work. Used in value editor, script area, realtime browser, plugin editor, loop editor, file browser and others under `app/dashboard/games/[gameId]`.

### `Ansekai/frontend/src/components/ui/confirm-dialog.module.css`
Styles `.modal`, `.subject`, `.points`, `.text`, `.actions`, `.cancel`, `.calm`, `.danger`.

### `Ansekai/frontend/src/components/ui/empty.tsx`

#### `EmptyProps`
`icon` (the paths of an icon on a 24 grid), `title`, `children` (what will be here and how it gets here), optional `action` (a button or a link, it gets its look here), `card` (default false; true when it is the whole card and doesn't stand in one).

#### `Empty(props)`
A place that has nothing in it yet. It says what comes there and offers the next step: the icon in a rounded box, the title as an `h3`, the text and the action, all in the middle. It has no state. Used for a game without players (`user-list.tsx`, `data-browser.tsx`), a player without saved keys (`data-browser.tsx`) and a game without deploy keys (`deploy-keys.tsx`). A search or a filter that finds nothing is no such place, there a line of text is enough.

### `Ansekai/frontend/src/components/ui/empty.module.css`
Styles `.empty` and `.icon`. `data-card` gives it the color of a card and a height of at least `24rem`. A link or a button right inside of `.empty` is a dark pill.

### `Ansekai/frontend/src/components/ui/more-icon.tsx`

#### `MoreIcon()`
Three dots drawn as SVG circles, 18x18, centered in the box (a text "..." sits on the text baseline and never looks centered). Used in `user-list.tsx` and `admin-panel.tsx`. No CSS file.

### `Ansekai/frontend/src/components/ui/segmented.tsx`

#### `SegmentedProps<Value>`
`label` (for screen readers), `value`, `options` (`{ id, label }[]`), `onChange(value)`. Generic over the string type of the ids.

#### `Segmented(props)`
A row of pills instead of a native select. It is a `radiogroup` of `radio` buttons. The selected pill is shown by a sliding `thumb` element positioned with CSS variables `--count` (number of options) and `--index` (index of the chosen one; `max(findIndex, 0)`, so an unknown value shows the first). Used in the admin panel and its tabs (`admin-panel.tsx`, `incidents.tsx`, `pre-registrations.tsx`, `plan-requests.tsx`, `operations.tsx`), the plan apply form and the world editor.

### `Ansekai/frontend/src/components/ui/segmented.module.css`
Styles `.segmented` and the sliding `.thumb`. On a phone long names go over more than one line.

### `Ansekai/frontend/src/components/ui/select.tsx`

#### `SelectOption`
`{ value, label, color?, font? }`. `color` draws a small swatch. `font` is a CSS `font-family`, the label is written in it, in the list and on the button.

#### `SelectProps`
`label`, `value`, `options`, `placeholder` (default "Choose…"), `small`, `className`, `onChange(value)`.

#### `Place`
Type `{ left, top, width, up }`, where the list goes.

#### `listHeight`
`260`. If there is less room than this under the button and more room above, the list opens upward.

#### `Select(props)`
A site-styled select replacing the browser one. The list is drawn with `createPortal` into `document.body`, so it floats over everything and a node on a zoomed canvas can show it whole. Inside an open `<dialog>` it goes into the dialog, because nothing behind one can be reached. The button has role `combobox` and classes `nodrag nowheel` (so the canvas does not drag or zoom). State: `open`, `active` (highlighted index), `place`.

Effects:
- layout effect on `open`: measures the trigger and sets `place` (6px gap; width at least 140; `host`, the element the list goes into).
- effect on `open`: while open, a pointerdown or wheel outside both the trigger and the list, and any window resize, closes it (so the list never floats away).
- effect on `active`/`open`: scrolls the active item into view (`block: "nearest"`).

Inner functions:
- `show()`: sets `active` to the selected index (or 0) and opens.
- `choose(next)`: closes, gives focus back to the button, and calls `onChange` only if the value actually changed.
- `keys(event)`: ArrowDown, ArrowUp, Home, End move the active item (or open the list if closed); Enter or Space chooses (or opens); Escape closes and stops propagation (so a parent dialog does not also close); Tab closes.

The list sets `data-lenis-prevent` so smooth scroll leaves its wheel alone. With no options it shows "Nothing to choose yet". Items use `aria-selected` and ids `${id}-${index}` for `aria-activedescendant`. Used in module limits, apply form, access rules, exclusive switch, Kumi area, plugin editor, mail editor (its fonts use `font`) and more.
Edge: the list text "Nothing to choose yet" and the default placeholder are English only (not translated here).

### `Ansekai/frontend/src/components/ui/select.module.css`
Styles `.trigger`, `.small`, `.placeholder`, `.swatch`, `.chevron`, `.list`, `.up`, `.tick`, `.none`, `.active`.

### `Ansekai/frontend/src/components/ui/side-menu.tsx`

#### `icons`
A record from icon name to SVG path content on a 24 grid: home, sdk, auth, data, realtime, storage, cache, mail, content, plugins, loops, rooms, worlds, setup, site, docs, landing, network, users, plans, waitlist, requests, jams, incidents, stats, operations, observe, lock. They use the text color.

#### `SideMenuItem`, `SideMenuGroup`
`SideMenuItem` is `{ href, icon, label, exact? }`. `SideMenuGroup` is `{ label?, items }`.

#### `SideMenu({ label, back, groups, action })`
The left menu of a game page and of the admin side. Shows a back link (with `Arrow`) and a `nav`. A group with a `label` is drawn as a titled block; a group without one has its items placed directly. Uses `usePathname` to find the open page. The optional `action` (`{ icon, label, onClick }`) is a button below the pages, apart from them: the admin side has "Lock" there. Used by `game-menu.tsx` and `admin-panel.tsx`.

#### `MenuLink({ item, pathname })` (private)
Renders one link. It is current (`aria-current="page"`) when the path equals the href or starts with `href + "/"`; with `exact` only equality counts (use it for a root like the game home, which would otherwise match every sub page). `icons[item.icon]` is undefined for an unknown icon name, so the svg is just empty (no error).

### `Ansekai/frontend/src/components/ui/side-menu.module.css`
Styles `.menu`, `.back`, `.menuGroup` and the links.

### `Ansekai/frontend/src/components/ui/switch.tsx`

#### `SwitchProps`
`label`, optional `text` (small explanation), `checked`, `onChange(checked)`.

#### `Switch({ label, checked, disabled, onChange })`
Only the switch, for a list whose rows say what it is about, like the servers of the Network page. `label` is its name for who can't see the row.

#### `SwitchRow(props)`
A whole row that flips: a `<button role="switch">` with the words on the left and a track and knob on the right; the click works anywhere on the row. Used in the admin payments panel, the admin panel, the docs editor and the setup form.

### `Ansekai/frontend/src/components/ui/switch.module.css`
Styles `.bare`, `.row`, `.words`, `.track`.

## world

### `Ansekai/frontend/src/components/world/particle-field.ts` — builds the 110000 points and their shaders

A shader is a small program that runs on the graphics card (GPU). The vertex shader moves each point; the fragment shader colors each pixel. The points morph between three shapes: rain, a galaxy disk, and a globe. All morphing happens on the GPU, so the browser only updates a few numbers each frame. It uses `three` (a WebGL library).

#### `count`, `radius`, `land`
`110000` points, globe radius `1.3`, and `-0.06`: terrain noise above this is land.

#### `vertexShader` (GLSL string)
Uniforms: `uTime`, `uFall`, `uDisk`, `uGlobe`, `uTurn`, `uPixel`. Per-point attributes: `aRain`, `aDisk`, `aTone`, `aColor`, `aSeed`, plus the built-in `position` (the globe position). Helpers `aroundY` and `aroundX` build rotation matrices. In `main`: `toDisk` and `toGlobe` are smoothsteps of `uDisk`/`uGlobe` shifted by the point's seed (so points do not all move together). Rain falls with `mod` wrap-around. The disk rotates with time. The globe rotates with `uTurn`. The final place mixes rain to disk to globe. A sine drift (`flight`) pushes points off their line in between shapes. `facing` dims the far side of the globe to a faint glow. `vColor` mixes the tone and the globe color. `gl_PointSize` scales with `uPixel` and distance.

#### `fragmentShader` (GLSL string)
Makes points round: discards pixels farther than 0.5 from the center and fades toward the edge. Output color times 0.85. Combined with additive blending, overlapping points glow.

#### `tones`, `sea`, `shore`, `peak`, `regionLight`
Colors. `tones` are the four galaxy colors (orange, pink, violet-blue, cyan). `sea`, `shore`, `peak` color the globe (deep blue, cyan, light violet). `regionLight` is a bright orange (multiplied by 3) for the few dots that stand for server regions.

#### `tone(along)`
Maps 0..1 to a color along the `tones` gradient (clamped to 0.999 so the index never overruns). Used for the galaxy color by distance from the center.

#### `terrain(x, y, z)`
Layered sine/cosine waves that read as continents on a sphere. Returns a height number; compared with `land`. Not real geography.

#### `buildField()`
Exported. Returns `{ points, material }`. Steps for each point: place it on a spiral (golden angle `2.39996`) over the sphere; if it lands in the sea, re-roll the position up to 12 times with 90 percent chance each, so most points end on land; compute the globe position and color (sea color, or shore-to-peak blend by height); with chance `0.0012` on land, make it a bright region dot; random rain position; galaxy position with three arms, spiral angle, and a thin thickness; tone from distance; random seed. It then builds a `BufferGeometry` with those attributes and a `ShaderMaterial` (transparent, `depthWrite: false`, additive blending, all uniforms start at 0 except `uPixel` 1). `frustumCulled = false` because the shader moves points outside the bounding box the CPU knows. Cost: building 110000 points takes a moment, which is why `ParticleStage` builds only when the section is near. The caller must dispose geometry and material. Uses `Math.random`, so each visit is a different planet.

### `Ansekai/frontend/src/components/world/particle-stage.tsx` — the WebGL canvas and its frame loop

#### `distance`, `sideShift`, `ramp`
`distance = 5.6` (camera distance), `sideShift = 0.2` (how far to push the globe to the side in wide frames), `ramp` is `THREE.MathUtils.smoothstep`.

#### `ParticleStage({ progress })`
`progress` is a ref to a number 0..1 (scroll progress, written by `ScrollWorld`). Returns an `aria-hidden` div that holds the canvas.

An effect waits with an `IntersectionObserver` (`rootMargin: "100% 0px"`, i.e. one screen early) and calls `start` once. `start`:
1. Creates a `WebGLRenderer` (alpha, no antialias) in try/catch; if WebGL is not available it quietly stops (no globe, the page still works).
2. Checks reduced motion. Makes scene, `PerspectiveCamera(35)`, a `THREE.Timer`, and the pointer look values.
3. Pixel ratio capped at 1.75. Adds the canvas to the holder. Builds the field.
4. `resize()`: sets size, aspect, and `reach` (camera distance grows on narrow frames). `setViewOffset` puts the globe to one side on wide frames (aspect over 1.2) and up on tall ones, leaving room for the words. Sets `uPixel` from pixel ratio and height.
5. `draw()`: updates the timer; `eased` follows `progress.current` with exponential smoothing (`1 - exp(-delta*6)`), or stays 1 for reduced motion (final globe, no motion); the camera look eases toward the pointer; sets uniforms: `uTime` grows, `uFall = eased*6`, `uDisk = ramp(eased, 0.12, 0.42)`, `uGlobe = ramp(eased, 0.56, 0.86)`, `uTurn = eased*2.6 + time*0.05`; positions the camera and renders.
6. `loop()`: draws and asks for the next frame only while `visible`.
7. `pointer(event)`: stores the pointer as -0.5..0.5 target (passive listener on window).
8. An `IntersectionObserver` pauses the loop when off screen and restarts it when back. A `ResizeObserver` calls `resize()` (and redraws once in reduced motion, since there is no loop).
9. `stop` cancels the frame, disconnects observers, removes the listener, disposes geometry, material and renderer, forces context loss (frees the GPU context) and removes the canvas.
Cleanup runs `nearby.disconnect()` and `stop()`. `stop` starts as an empty function, so cleanup before `start` is safe.

### `Ansekai/frontend/src/components/world/particle-stage.module.css`
Styles `.stage`, the holder for the canvas.

### `Ansekai/frontend/src/components/world/scroll-world.tsx`

#### `cuts`
`[0.2, 0.6]`: scroll progress points where the text stop changes. With two cuts there are three stops, so `stops` should have three items (the code does not enforce it; (unclear: the landing page passes exactly three)).

#### `clamp(value)`
Limits a number to 0..1.

#### `ScrollWorld({ stops })`
`stops` is a list of `{ title, text }`. Renders a tall `section` (the track), a backdrop, and a pinned (sticky) area with the `ParticleStage` and an ordered list of the stops; the list item whose index equals `stop` gets the `current` class. Used once in `app/page.tsx`.

An effect defines `measure()` and runs it at start and on `scroll` (passive) and `resize`:
- `passed = clamp(-top / (height - viewportHeight))`, the scroll progress inside the track; written to `progress.current` (a ref, so no re-render per frame).
- `arriving` and `leaving` fade the page dark when the section comes in and out; the result is written as CSS variable `--dark` on the section (`arriving * (1 - leaving)`).
- `setStop(count of cuts passed)` (React state, re-renders only when the value changes).
`room` uses `max(..., 1)` to avoid dividing by zero.

### `Ansekai/frontend/src/components/world/scroll-world.module.css`
Styles `.track` (tall), `.backdrop` (dark overlay driven by `--dark`), `.pin` (sticky), `.field` (canvas area), `.stops` and `.current`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kAccountSteps` | 0, 1000, 2500, 5000, 10000 cents | Quick limits for the account |
| `kGameSteps` | 0, 500, 1000, 2500 cents | Quick limits for a game |
| max typed limit | $100,000 (in `centsOf`, `lib/billing`) | Above it the input is invalid |
| `seenKey` | `ansekai-cookie-notice` | localStorage key for the cookie notice |
| cookie delay | 1200 ms | Wait before showing the notice |
| `irisEvent` | `ansekai:iris` | Window event name |
| `closeMs` / `openMs` / `stuckMs` | 480 / 560 / 8000 ms | Iris timings |
| Reveal rootMargin | `0px 0px -8% 0px` | Triggers a bit before the bottom edge |
| Lenis `lerp` | 0.085 | Smoothness of scroll |
| Lenis anchor offset | -90 px | Section links stop above the header |
| `maxDegrees` | 7 | Tilt of `TiltCard` |
| `listHeight` | 260 px | Select opens up below this room |
| Select min width | 140 px | Minimum list width |
| `width` / `height` (color picker) | 268 / 340 px | Size of the panel, the height is a guess for its place |
| `least` (slider) | 10 percent | What every side of a comparison keeps |
| step of the arrow keys (slider) | 4 percent | How far a handle moves |
| `slow` (fold) | 420 ms | Opening and closing |
| `count` | 110000 | Particles |
| `radius` | 1.3 | Globe radius |
| `land` | -0.06 | Noise cut for land |
| `distance` / `sideShift` | 5.6 / 0.2 | Camera distance and side offset |
| pixel ratio cap | 1.75 | Renderer pixel ratio |
| `cuts` | 0.2, 0.6 | Scroll points for text stops |

## Things that bite

- `SpendLimit` keeps its own copy of `overage`. If the parent re-renders with a new `initial`, the copy is not updated (`useState` only uses the first value). Reload the page or add a `key` to reset.
- `SpendLimit`'s numbers are cents, but the input is dollars. Always go through `centsOf` and `centsText`.
- `SpendLimit` text strings are English only here, unlike `CookieNotice`, which uses translations.
- `IrisTransition` skips links to `/api`, to the same path, and links with `data-iris="off"`. Add `data-iris="off"` to any link that changes tabs in place, or the ink will play for no page change.
- `IrisTransition` only listens when mounted (in `app/layout.tsx`). `irisNavigate` does nothing without it.
- `ReturnAfterSignIn` runs `takeReturn()`, which consumes the saved address. Mount it only once, or the second copy sees nothing.
- `Select` closes on any wheel event outside it, and on resize. `Escape` calls `stopPropagation` so a dialog under it stays open.
- `ColorPicker` calls `onChange` at every move of the hand. A caller with steps to undo has to put them together, like the mail editor does with a group.
- `ColorPicker` gives only colors like `#5b4bff`. Its `value` must have that form too, any other text counts as black in the field.
- `ConfirmDialog` is shown by existing. If the parent keeps it mounted after close, it will not reopen (`showModal` runs only on mount). Render it conditionally.
- `ParticleStage` and the shader: any attribute name must match between `buildField` and `vertexShader`. Buffers must be disposed (done in `stop`).
- `ScrollWorld`: the number of `stops` should be `cuts.length + 1`.
- `Article` runs in the build. Anything in it that asks for a header, a cookie or the backend stops the build of all these pages, also a component it only uses.
- `Choices` takes the pictures by the order of the sections on the page. The order of `theirs` in `lib/pages/worlds.ts` has to be the same.
- `AppMark` uses `dangerouslySetInnerHTML`; only constant SVG from `lib/known-apps` may ever go in.
- `LegalPage` returns not found on a node; legal text and seller come from the admin setup, not from this file.
- Respect reduced motion: `IrisTransition`, `SmoothScroll`, `Slider`, `Fold` and `ParticleStage` check `prefers-reduced-motion`. New motion code should too.

## How to change it

1. Add a quick limit amount: edit `kAccountSteps` or `kGameSteps` in `billing/spend-limit.tsx` (values in cents). The server still decides the real maximum.
2. Add a menu icon: add a key and SVG path to `icons` in `ui/side-menu.tsx` (24 grid, stroke style), then use that key as `icon` in the `SideMenuItem` of `game-menu.tsx` or `admin-panel.tsx`.
3. Add a legal document: add the key to `LegalDocument`, `legalPaths` and the text in `lib/legal`; add its name in `names` in `legal/legal-page.tsx`; add the regex token in `legal/legal-links.tsx`; add an `app/<name>/page.tsx` calling `LegalPage` and `legalMetadata`.
4. Add a known AI app mark: add an entry to `apps` in `lib/known-apps.ts` (a `match` regex, `color`, `name`, `svg`); `AppMark` picks it up with no change.
5. Change the globe: shapes and colors live in `buildField` and the shaders in `world/particle-field.ts`; the scroll timing is in `ParticleStage.draw` (the `ramp` ranges) and `cuts` in `scroll-world.tsx`. Keep `cuts.length + 1` equal to the number of stops sent from `app/page.tsx`.
6. Add a kind of block to the pages: add it to `Block` in `lib/pages/types.ts` and draw it in `Piece` in `pages/article.tsx`. If it needs the whole width, name it in `isWide` of `Part` too.
7. Change the transition speed: `closeMs`, `openMs` in `motion/iris-transition.tsx`, and keep the CSS animation durations in `iris-transition.module.css` the same.
