# frontend-dashboard-root — part 1: dashboard shell, navigation and games list

## What this part is

Ansekai is a game backend platform. A game developer signs in to a web panel (the "dashboard") to create games and manage them. This panel is a Next.js app (React, App Router) in `Ansekai/frontend`. This part is the root of the dashboard: the folder `Ansekai/frontend/src/app/dashboard`, files at its top level only. Sub-routes (`plans`, `balance`, `account`, `games`) live in sub-folders and are other parts of the guide.

The five files here do these jobs:
- `layout.tsx` is the shell that wraps every `/dashboard/...` page. It draws the header (logo, navigation, avatar, sign-out) and the warning banners.
- `dashboard-nav.tsx` is the row of top links (Games, Plan, Balance, Account, Admin).
- `sign-out-button.tsx` is the button that logs you out.
- `page.tsx` is the page at `/dashboard`. It shows a welcome line, the games list and a plan card.
- `games-panel.tsx` is the games list plus the "Create game" dialog.

Words used here: "main" is the central Ansekai server (backend) that owns accounts and the database. The frontend talks to it over HTTP. A "node" is a game server in some region that actually runs a game. A "region" is a named group of nodes (for example a city). A "plan" is Solo, Studio or Live, each with limits (such as the number of games). "Unlimited" is a special mode where the server admin lifted all limits. A "hold" means the admin suspended or banned the account. The file `dashboard.module.css` (same folder, not in this chunk) holds all the styles; every file here imports it as `styles`.

## How it works from start to finish

```
browser GET /dashboard
   |
layout.tsx  DashboardLayout (server component)
   |-- header: Logo + <Suspense> Chrome  (getSite + getCurrentUser)
   |        Chrome -> DashboardNav (client), avatar link, SignOutButton (client)
   |-- main:  <Suspense> HeldNotice, PlanNotice </Suspense>
   |          {children}  <-- page.tsx
   |-- ReturnAfterSignIn (client, redirects if a saved return address exists)
page.tsx  DashboardPage -> <Suspense> Overview
   Overview: getCurrentUser (no user -> redirect /login)
             getGames + getRegions in parallel
             renders greeting, GamesPanel (client), plan card
GamesPanel: "Create game" -> dialog -> POST /api/games -> router.refresh()
```

Server versus client: `layout.tsx` and `page.tsx` have no `"use client"`, so they run on the server and can call the backend directly (`getCurrentUser`, `getGames`, `getRegions` in `@/lib/auth`, which fetch from the main with the visitor's cookie). The other three files have `"use client"` because they use hooks (`usePathname`, `useState`, `useRef`, `useRouter`) or browser events.

Slow data is wrapped in `<Suspense>`. React shows the fallback at once, then streams the real content when the data arrives. That is why `layout.tsx` splits its work into three small async components. Each one calls `getSite()` and `getCurrentUser()` itself. `getCurrentUser` is not memoized: each call returns null at once if the request has no cookie, otherwise it does a fresh `fetch` of `/api/auth/me` with `cache: "no-store"` (any failure or non-OK answer also gives null). So one page load can call `/api/auth/me` several times.

Creating a game, step by step:
1. The user clicks "Create game". `open()` resets the form, picks a healthy default region, opens the native `<dialog>` with `showModal()` and starts a ping to every region.
2. The user types a name and picks a region card, then submits.
3. `submit()` POSTs `{ name, region }` as JSON to `/api/games`. On success it closes the dialog and calls `router.refresh()`, which re-runs the server components so the new game appears. On failure it shows a message from `errorMessages`.

## Files

### `Ansekai/frontend/src/app/dashboard/dashboard-nav.tsx` — the top navigation links

A client component. It needs `usePathname()` to know which link is current, so it must run in the browser.

#### `DashboardNav({ words, adminPath, plans = true })`
- Parameters: `words` is the `dashboard` part of the language dictionary (`Dictionary["dashboard"]` from `@/lib/i18n`); `adminPath` is an optional secret admin URL segment (only admins get one); `plans` is a boolean, default `true`.
- Returns a `<nav aria-label="Panel">` with one Next.js `<Link>` per entry.
- Link list, built in order: Games (`/dashboard`), then only if `plans` is true: Plan (`/dashboard/plans`), Balance (`/dashboard/balance`) and Costs (`/dashboard/costs`), then Account (`/dashboard/account`), then only if `adminPath` is set: Admin (`/${adminPath}`).
- The comment in the code gives the reason for `plans`: a server that lifted every limit has no plans to show.
- Current page marker: a link gets `aria-current="page"` if the path equals its href, or if the href is not `/dashboard` and the path starts with `href + "/"`. The `/dashboard` home link is exact-match only, otherwise it would be "current" on every sub-page. Example: on `/dashboard/games/abc`, no link is marked (there is no Games sub-path rule, `/dashboard` is exact only), on `/dashboard/plans/x`, Plan is marked. The CSS (in `dashboard.module.css`) presumably styles `aria-current` (unclear: not read in this chunk).
- Called by: `Chrome` in `layout.tsx`. No side effects.
- Edge case: while `Chrome` is loading, the layout shows an empty `<nav className={styles.nav} />` as a fallback.

### `Ansekai/frontend/src/app/dashboard/games-panel.tsx` — games list and "Create game" dialog

A client component with the most logic in this part. It receives data from `page.tsx` and does not fetch the list itself.

#### `GamesPanelProps` (type)
Fields: `games: Game[]` (the account's games), `gameLimit: number | null` (null means no limit), `regions: Region[]`, `defaultRegion: string`, `closed: boolean` (no server takes new games now), `words` (what it says about closed regions and new games, from `dictionaries` in the language of the site). `Game` and `Region` come from `@/lib/auth`. A `Game` has `id`, `name`, optional `locked`, `createdAt`, `region`, `down`, `pending`. A `Region` is one with a server that takes new games, it has `name`, `servers` (those servers), `healthy` (servers that answer), and `probe` (address of a healthy server to time a ping to; empty string means the site itself; null means none answers).

#### `errorMessages` (constant)
Maps error codes sent by `/api/games` to text for the user: `invalid_name` (name must be 1 to 60 characters), `name_taken`, `game_limit`, `unknown_region`, `region_down`, `node_down`. Text is English only (this panel part is not translated, unlike the layout). `region_closed` and `new_games_closed` come from `words` instead, so they follow the language of the site.

#### `defaultError` (constant)
"Something went wrong. Try again." Used when the error code is not in `errorMessages` or the body is not JSON.

#### `tones` (constant)
Six pastel hex colors used as badge backgrounds.

#### `tone(name)`
Picks a color for a game badge. It walks the letters, computing `sum = (sum * 31 + charCode) % 9973`, then returns `tones[sum % 6]`. The same name always gives the same color. Pure, no side effects. Called in the list render.

#### `createdOn(date)`
Formats an ISO date string as a short US date ("Dec 21, 2026") using `toLocaleDateString("en-US", { dateStyle: "medium", timeZone: "UTC" })`. UTC is fixed so server and browser render the same text (avoids a hydration mismatch).

#### `serversOf(region)`
Text under a region name. If `healthy` is 0: "Down right now". Otherwise "N server(s)", plus ", H healthy" when some are down. Example: servers 3, healthy 2 gives "3 servers, 2 healthy".

#### `healthOf(region)`
Returns `"down"` (none healthy), `"partial"` (some healthy) or `"healthy"`. It goes into `data-health` so CSS can color the dot.

#### `closeOnBackdrop(event)`
Click handler on the `<dialog>`. A native dialog's backdrop counts as a click on the dialog element itself. The function checks that the click target is the dialog and that the click coordinates are outside the dialog's box (`getBoundingClientRect`), and only then calls `close()`. This stops clicks inside the form from closing it.

#### `GamesPanel({ games, gameLimit, places, plan, regions, defaultRegion, closed })`
The component. `places` are the game jams of the account that hold no game yet: while there is one, the window for a new game asks which jam the game is for ([frontend-jams](../frontend-jams/part-1.md#which-jam-a-game-is-for)), and the plan counts as full without them. `plan` is the name of the plan. State and refs:
- `router` from `useRouter()`, used for `refresh()`.
- `modal` ref to the `<dialog>`.
- `name`, `region`, `error`, `pending` (a request is in flight), `pings` (map region name to milliseconds, or null for no answer).
- `full` = `gameLimit !== null && games.length >= gameLimit`.

Inner function `open()`: clears name, error and pings; chooses the region: the default region if it exists and has healthy servers, else the first region with healthy servers, else the default anyway; calls `showModal()`; then for each region with a non-null `probe` it starts `timePing(probe)` (from `@/lib/ping`) without waiting, and stores each result in `pings` as it arrives. Each region card therefore shows its number as soon as that region answers.

Inner function `submit(event)`: stops the normal form submit; sets `pending`; clears `error`; `fetch("/api/games", POST, JSON { name, region? })`. The `region` key is sent only when there is at least one region. On `response.ok` it closes the dialog and runs `router.refresh()`. Otherwise it reads `{ error }` from the body (a failed JSON parse gives null) and shows the mapped message; when the region or every server was closed since the page was drawn it also refreshes, so the next pick is among those that are left. A thrown fetch (network down) shows "Can't reach the server. Check your connection." Finally `pending` goes false. `pending` goes back to false at the end on every path (success, error answer, thrown fetch).

Render:
- Header with `<h2>Games</h2>`. If `full`, a link "Upgrade to add more" to `/dashboard/plans`, else a "Create game" button calling `open`. While `closed` there is no button, and a line says that new games are closed and the ones there go on.
- The `<dialog>` with `aria-labelledby="create-title"` and `onClick={closeOnBackdrop}`. It contains a form: title with an "x" close button; a Name input (`maxLength={60}`, required, autofocus); and if there are regions, a "Region" fieldset explaining that the game stays on a server of the chosen region for good. Each region is a `<button role="radio">` in a `role="radiogroup"`, with `aria-checked`, disabled when `healthy === 0`, and `data-health`. A region shows its name, a ping badge (only if `probe !== null`), and the servers text. The ping badge shows "··· ms" while waiting, "no answer" when the ping is null, else "N ms"; its `data-speed` comes from `speedOf(ping)` ("fast" under 80 ms, "ok" under 180, else "slow"). Then an error paragraph (`role="alert"`) and Cancel/Create buttons; Create is disabled while pending and reads "Creating...".
- Empty state when there are no games: the engineer picture `/characters/engineer.webp` with "No games yet".
- Otherwise a `<ul>` list. Each item links to `/dashboard/games/{id}`, shows a colored badge with the first letter of the name (uppercased), the name, "Created {date}", and extra lines: `locked` gives "Stopped: over the game limit of your plan."; `pending` gives "Opening on a server of {region}..." ; `down` and not `pending` gives "This node has a problem, we are working on it." A region chip shows `game.region` if set.
- Edge cases: `game.name[0]` is the first UTF-16 unit, so an emoji name could show half a character; an empty name would crash, but the server limits names to 1-60 characters. The server also enforces the game limit, so `full` is only a UI hint.
- Called by: `Overview` in `page.tsx`.

### `Ansekai/frontend/src/app/dashboard/layout.tsx` — the shell around all dashboard pages

A server component file with three helper components and the default layout.

#### `Chrome()`
Async server component. Fetches `getSite()` and `getCurrentUser()` in parallel. `getSite()` (from `@/lib/site`) returns site settings including `language`; it reads the `x-ansekai-client` request header set by the custom server. Gets `words = dictionaries[site.language].dashboard` (English and Turkish exist). Renders `DashboardNav` with `adminPath={user?.adminPath}` and `plans={user?.plan !== "unlimited"}`; an avatar link to `/dashboard/account` (when there is a user) showing `user.avatar` as a plain `<img>` (the ESLint rule is disabled on purpose: the picture is behind a cookie so there is nothing to optimize) or `initials(displayName, email)` from `@/lib/initials` (two letters); and `SignOutButton` with the translated label. The link title is the display name, else the email.

#### `HeldNotice()`
Shows a status paragraph when the account is suspended (`user.hold`). Returns null if there is no hold. The date comes from `hold.until` formatted with `toLocaleDateString(site.language)`, inserted into `words.until` ("until {date}"); with no date it uses `words.forGood` ("for good"). The final text is `words.suspended` with `{until}` replaced. A banned account "never gets this far" (the comment says so; the check is elsewhere).

#### `PlanNotice()`
Shows an alert paragraph when games were stopped for the plan's game limit or a payment failed. Returns null when: no user, or the user is on hold (the hold notice wins), or there is neither `lockedGames` nor `paymentFailed`. Message choice: if `lockedGames` is nonzero, `gamesLockedPayment` when `lockedByPayment` else `gamesLocked`; otherwise `paymentFailed`. `{count}` is replaced by the number of locked games. A "Pay again" link to `/dashboard/plans` is added unless the plan is "unlimited".

#### `DashboardLayout({ children })` (default export)
The layout. Structure: a page `div`, a header with `Logo` (links to `/dashboard`) and `Chrome` inside `<Suspense>` (fallback: an empty nav), then `<main>` with `HeldNotice` and `PlanNotice` in a `<Suspense fallback={null}>` followed by `children`, then `ReturnAfterSignIn` (a client component from `@/components/motion`). `ReturnAfterSignIn` calls `takeReturn()` (from `@/lib/return-to`) once on mount. It reads and removes a saved address from `sessionStorage` (null if storage fails) and, if one was saved (for example a program waiting on its consent page before a Google sign-in), calls `window.location.replace` with it. The type `LayoutProps<"/dashboard">` is a global Next.js typed-routes helper.

### `Ansekai/frontend/src/app/dashboard/page.tsx` — the `/dashboard` page

#### `metadata`
Page title "Games · Ansekai".

#### `Overview()`
Async server component. Gets the user; if none, `redirect("/login")`. Then loads games, regions and the site in parallel (`getGames()` throws if the backend answers non-OK, `getRegions()` returns an empty list with default "" on failure). Computes: `unlimited` (plan is "unlimited"); `plan` = `ownPlan(user, site.plans)`: its name and price, also when nobody can buy it any more; `used` = `games.length / user.gameLimit` capped at 1 (0 when there is no limit). Renders:
- Greeting: "Welcome, {displayName}" and the email.
- `GamesPanel` with `games`, `user.gameLimit`, `regions.regions`, `regions.default`.
- A plan card (`aside`) with the mage picture (`priority`), "Your plan", the plan name ("Unlimited" or plan.name), a price line ("Free every limit of this server is lifted" for unlimited, else price and note), usage text ("N games, no limit" or "N of L games used" with a meter `div` with `role="img"`, width `used * 100%`), and for non-unlimited users a button link to `/dashboard/plans` reading "Upgrade plan" while a dearer one is sold (`plan.dearer`), else "Change plan".

#### `DashboardPage()` (default export)
Wraps `Overview` in `<Suspense fallback={null}>`.

### `Ansekai/frontend/src/app/dashboard/sign-out-button.tsx` — the sign-out button

#### `SignOutButton({ label })`
Client component. Keeps a `pending` flag. `signOut()` sets pending, POSTs JSON to `/api/auth/logout`, and in `finally` calls `irisNavigate("/")` (from `@/components/motion/iris-navigate`). `irisNavigate` fires a window event `ansekai:iris` with the target; the motion component `iris-transition.tsx` listens, plays the iris transition, then does `router.replace(href)` and `router.refresh()` so the server components re-run without the session. Because of `finally`, you are sent to the home page even if the logout request failed (then the cookie may still be valid: unclear what the next visit does). The button is disabled while pending and never re-enabled, since the page is left.

### `Ansekai/frontend/src/app/dashboard/dashboard.module.css` (not in this chunk)
Styles for everything above (page, header, nav, games list, dialog, plan card). Class names used here: `page`, `header`, `nav`, `me`, `main`, `held`, `greeting`, `overview`, `planCard`, `guide`, `planPrice`, `usage`, `meter`, `planLink`, `games`, `gamesHead`, `limit`, `createModal`, `createForm`, `createHead`, `close`, `field`, `regions`, `regionText`, `regionName`, `ping`, `dot`, `check`, `error`, `createActions`, `cancel`, `empty`, `list`, `badge`, `gameName`, `down`, `region`, `signOut`. Global class `button` comes from global CSS.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `errorMessages` | 8 codes | API error code to user text in `games-panel.tsx` |
| `defaultError` | "Something went wrong. Try again." | fallback error text |
| `tones` | 6 pastel colors | badge backgrounds |
| name `maxLength` | 60 | matches the `invalid_name` text (1 to 60) |
| `tone` modulus / multiplier | 9973 / 31 | color hash |
| `speedOf` thresholds | under 80 ms fast, under 180 ms ok, else slow | ping colors (in `@/lib/ping`) |
| `pingRounds` | 3 (after one warm-up request) | best of 3 pings (in `@/lib/ping`) |
| `/api/games` | POST | creates a game |
| `/api/auth/logout` | POST | ends the session |
| `/api/network/ping` on a probe | GET | used by `timePing` |

## Things that bite

- `plans` prop of `DashboardNav` is true by default. The layout passes false only for plan "unlimited". If `getCurrentUser()` returns null, `user?.plan !== "unlimited"` is true, so plan links show.
- Each of `Chrome`, `HeldNotice`, `PlanNotice` and `Overview` calls `getCurrentUser()` separately, so a request can hit `/api/auth/me` several times.
- `GamesPanel` copies nothing from the server after create; it relies on `router.refresh()`. A game with `pending` stays visible until a later refresh (there is no polling in this file).
- Error text in `games-panel.tsx` and `page.tsx` is hard-coded English, while the layout and nav are translated through `dictionaries`. Adding a language does not translate these. Only what `words` holds, the texts about closed regions and new games, is in `dictionaries`.
- `closeOnBackdrop` needs both checks (target is the dialog, click outside the rect). Removing the rect check makes every click in the form padding close it.
- The `region` is sent only if `regions.length > 0`. A game stays on that region's server for good.
- The `hold` notice hides the plan notice. A suspended user gets only the first.
- `SignOutButton` always navigates away, even if the logout request failed.
- Region cards are disabled when `healthy === 0`, but `open()` can still keep a down default region as the selection if no region is healthy.

## How to change it

1. Add a nav link: in `dashboard-nav.tsx`, add an entry to `links` (decide if it is conditional like `plans`); add its label to `dashboard` in both `english` and `turkish` in `@/lib/i18n`; make the route folder under `app/dashboard`.
2. Add a new game-create error: add the code to `errorMessages` in `games-panel.tsx` and make the backend `/api/games` route return that code as `{ error: "code" }`.
3. Add a banner: write another async component in `layout.tsx` like `PlanNotice`, add its words to `dashboard` in `@/lib/i18n` for each language, and place it inside the `<Suspense>` in `DashboardLayout`.
4. Change what the plan card shows: edit `Overview` in `page.tsx`; the name and the price of the plan come from the server with the user (`planInfo`).
5. Add a field to the create dialog: add state in `GamesPanel`, an input inside the form, include it in the JSON body in `submit`, and handle it in the backend route.
