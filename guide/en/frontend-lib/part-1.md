# frontend-lib — part 1: auth, billing, color, countries, format, hero, i18n, initials, known-apps

## What this part is

`Ansekai/frontend/src/lib` is the small toolbox of the website. The frontend is a Next.js app (the panel where game developers log in, make games and pay, plus the landing page). **Ansekai** is the whole game backend product. The **main** is the one server that runs the site, the panel and the network; a **node** is an extra server that joins the main and holds games. The frontend only talks to the main's backend over HTTP.

This part covers nine files of that toolbox:

- `auth.ts` — server-side helpers that ask the backend "who is logged in?", "what games do I have?", and so on, plus the types of the answers.
- `billing.ts` — the types of subscriptions, prices and balance, and small functions that turn them into text like `$12` or `12 December 2026`.
- `color.ts`: turns a color like `#5b4bff` into hue, strength and light and back, and tells how well one color can be read on another.
- `countries.ts` — the list of countries a buyer may pick at checkout, and a guess from the browser language.
- `format.ts` — tiny display helpers: colors for avatars, "3 hours ago", bytes as "1.5 MB".
- `hero.ts`: the scenes behind the headline of the landing, and the script that picks one of them.
- `i18n.ts` — all texts of the site outside the landing page, in English and Turkish.
- `initials.ts` — two letters for an account without a picture.
- `known-apps.ts` — logos of AI apps (Claude, Cursor...) that connect to Ansekai over MCP.

The other files in the folder (`site-data.ts`, `site-fetch.ts`, `kumi/`, ...) are in other parts of this guide. This part only names them where these files import from them.

## How it works from start to finish

A page of the panel (a Next.js server component) is rendered on the server. It calls helpers from `auth.ts`. Those helpers copy the browser cookie and the visitor header to a `fetch` against the backend, and return typed JSON. Then the page passes the data to client components, which use `billing.ts`, `format.ts`, `initials.ts` and `i18n.ts` to show it.

```
browser request  ->  Next.js server page
                       |  getCurrentUser() / getGames() / getGame(id) / getBilling() ...
                       v
                   fetch  ${backendUrl}/api/...   (cookie + x-ansekai-client + secret headers)
                       v
                   backend answers JSON  -> typed value (User, Game, GameDetail, Billing ...)
                       v
        client components: priceText(), dayText(), bytes(), timeAgo(), initials(),
                           knownApp(), dictionaries[language].xxx
```

The language of a page: `site-fetch.ts` reads the site settings and uses `isLanguage()` to accept only `"en"` or `"tr"`. The page then picks `dictionaries[language].<section>` and passes it to a component as `words`.

## Files

### `Ansekai/frontend/src/lib/auth.ts` — types of backend answers and the server-side fetchers

The first line is `import "server-only"`, so Next.js refuses to bundle this file into browser code. It imports `cookies` and `headers` from `next/headers`, `redirect` from `next/navigation`, the type `Billing` from `billing.ts`, `backendHeaders` and `backendUrl` from `site-fetch.ts`, and the type `OwnPlan` from `plans.ts`.

#### `type User`
The logged-in account as `/api/auth/me` returns it. Fields: `id`, `email`, `displayName`, `avatar` (address of the picture, or null), `plan` (the id, or `"unlimited"` when the admin lifted every limit for everyone), `planInfo` (an `OwnPlan`: name, price a month, whether a dearer one is sold, and its limits, also for a plan nobody can buy any more; read it with `ownPlan` of `plans.ts`), `gameLimit` (null means no limit), `isAdmin`, `adminPath` (only the admin gets it; the admin page lives on a hidden path), `lockedGames` (games over the plan's game limit, stopped), `lockedByPayment` (the last subscription ended because a payment failed, not because of a cancel), `paymentFailed` (Paddle could not take a payment; Paddle is the payment company), `hold` (null, or `{status: "suspended" | "banned", until}`; `until` null means for good), `hasPassword` (only `/api/auth/me` tells it; an account that signs in with Google alone has none).

#### `type Game`
One row of the games list: `id`, `name`, `locked` (optional; over the game limit, so stopped and its settings cannot change), `createdAt`, `region` (picked once; the game stays on a server of that region), `down` (the server that holds the game stopped answering), `pending` (its server did not take the game yet; the main keeps trying for a while).

#### `type Region`
`{ name, servers, healthy, probe }`. `servers` is how many servers are in the region, `healthy` how many answer. `probe` is a healthy server address the browser can time a ping to; an empty string means the site itself and null means none answers.

#### Module setting types
These describe the settings of a game's "modules" (each module is one feature of the game backend: auth, data, realtime, plugins, storage, cache, content). They mirror the JSON the backend sends.
- `ModuleMode` — `"http" | "websocket" | "webtransport" | "tcp" | "udp"`: how clients connect to the module.
- `ModuleDelivery` — `"reliable" | "reliable_unordered" | "sequenced" | "unreliable"`: how packets are delivered.
- `ModuleEncryption` — `"chacha20_poly1305" | "aes_256_gcm" | "aes_128_gcm" | "aes_256_gcm_siv" | "aes_128_gcm_siv" | "aria_256_gcm"`.
- `ModuleKeyExchange` — `"tls" | "ml_kem_512" | "ml_kem_768" | "ml_kem_1024"`: how the session key is agreed (ML-KEM is a post-quantum method).
- `BrowserMode` — `"webtransport" | "websocket"`: what a browser may use.
- `RateRule` — `{scope: "ip" | "any", windowSeconds, maxRequests, blockSeconds}`: one rate-limit rule.
- `ModuleToken` — `{type: "opaque" | "jwt_hs256" | "jwt_eddsa" | "paseto_v4_public", days, publicKey}`: the kind and life of login tokens.
- `ModuleLimits` — `{rules: RateRule[], allow: string[], block: string[]}`: rate rules plus allow and block lists.
- `ModuleConfig` — `mode`, `delivery`, `encryption`, `keyExchange`, `sdkAccess`, `exclusive` (only this connection answers now), `exclusiveFrom` (when that starts; may be later than now, or null), `browser` (what a browser takes while the module is on TCP or UDP, in the order it tries them), `limits`.
- `DataAccess` — `"private" | "public" | "server"`; `DataSettings` — optional `defaultAccess` and a `keys` map of per-key access.
- `RealtimeAccess` — `"public" | "players" | "shared" | "server"`; `RealtimeSettings` — optional `defaultAccess` and a `paths` map.
- `StorageAccess` — `"private" | "players" | "public"`.
- `FileRoad` — `"auto" | "http" | "websocket" | "webtransport"`: where the bytes of files go. `auto` follows the storage module's connection.
- `StorageSettings` — optional `playerUploads`, `maxFileSize`, `defaultAccess`, `maxFilesPerPlayer`, `fileRoad`.

#### `type GameDetail`
`Game` plus `apiKey`, `modules` (an object with the seven modules `auth` (config plus `token`), `data` (plus `settings`), `realtime` (plus `settings`), `plugins`, `storage` (plus `settings`), `cache`, `content`), `authMethods` (`emailPassword`, `guest`, `guestDays` where guests not seen for that many days are removed and 0 keeps them, `google`, `googleClients`) and `sdks` (list of names).

#### `backendRequest()` (private, async)
Builds the headers for every backend call: `cookie` is the full cookie string of this request, plus whatever `backendHeaders(...)` returns for the `x-ansekai-client` header (the real visitor address the custom server named, with the secret that makes the backend believe it). Reads request-scoped state, so it only works while rendering a request. Called by every fetcher below.

#### `getCurrentUser(): Promise<User | null>`
Asks `GET /api/auth/me`. If the request has no cookie at all it returns null without calling the backend. A non-OK answer or any thrown error also gives null (never throws). `cache: "no-store"`, so it is never cached. Used by `app/login/page.tsx`, `app/dashboard/layout.tsx`, `app/dashboard/page.tsx` and the plans pages. Null means "not logged in" to the caller.

#### `getBilling(): Promise<Billing>`
Asks `GET /api/billing`. On a non-OK answer or an error it returns `{ enabled: false }`, which means "payments are off". So a backend failure looks like "no Paddle". Used by plans, checkout, account, balance and game settings pages.

#### `type PlanRequest`
A request to the admin for a plan: `id`, `kind` (`"individual" | "company"`), `name`, `company`, `plan`, `purpose`, `message`, `status` (`"pending" | "approved" | "rejected"`), `createdAt`, `decidedAt` (or null).

#### `getCosts(): Promise<Costs | null>`
What the games of the account cost in the month that runs, from `GET /api/costs`. Null when the backend refuses or can't be reached. The types are in `costs.ts`.

#### `getPlanRequest()`
Asks `GET /api/plan-requests`. Returns `{ open, request }`: whether the form that asks the admin for a plan is open, and the latest request of this account. On failure returns `{ open: false, request: null }`. Used by the `plans/apply` and `plans/checkout` pages.

#### `getGames(): Promise<Game[]>`
Asks `GET /api/games` and returns `body.games`. Unlike the ones above it **throws** `Error("Loading games failed with <status>")` when the answer is not OK. Used by the dashboard, account, checkout and the "down" page.

#### `getRegions()`
Asks `GET /api/regions`. Returns `{ regions: Region[], default: string }` (a new game opens on a server of the region the user picks; `default` is the pre-selected one). On a non-OK answer returns an empty list and an empty default. A network error is **not** caught here and will throw. Used by `app/dashboard/page.tsx`.

#### `getGame(id): Promise<GameDetail | null>`
Asks `GET /api/game?id=<id>` (id goes through `encodeURIComponent`). 404 or 401 gives null (no such game for this account). 503 means the game's server is down or has not taken the game yet: the function calls `redirect("/dashboard/games/<id>/down")`, which throws Next's redirect, so the caller never gets a value. Any other non-OK status throws `Error("Loading the game failed with <status>")`. Used by every page under `app/dashboard/games/[gameId]/`.

#### `type OAuthRequest`
What the consent page shows: `client` (`name`, `uri`, `logo`, `redirectHost`), `scopes` (list of strings), `games` (`{id, name}` the user can pick from), `previous` (earlier grant: `{scopes, games}` where games null means all, or null if none), `user` (`email`, `name`). OAuth here is the sign-in flow where a program (like an AI assistant over MCP) asks to use the user's account.

#### `getOAuthRequest(id)`
For the `/connect` consent page. Returns null without calling the backend if the request has no cookie or if `id` does not match `/^[0-9a-f-]{36}$/` (a UUID shape; this also keeps odd characters out of the URL). Otherwise `GET /api/oauth/request?id=<id>`; non-OK gives null. Does not catch network errors. Used by `app/connect/page.tsx`.

### `Ansekai/frontend/src/lib/billing.ts` — money and subscription types and text helpers

Imports `freePlan` and the type `Plan` from `plans.ts`. Pure functions, no network. Usable on server and in the browser.

#### `type Interval`
`"month" | "year"`.

#### `type Subscription`
A Paddle subscription as the backend keeps it: `id`, `status` (`"active" | "trialing" | "past_due"`), `plan`, `planName`, `interval`, `cents` and `currency` (what it really costs, which can be another price than the one the plan is sold for now; missing until Paddle was asked), `periodEndsAt`, `cancelAt` (a cancel that waits for the end of the period), `paidPlan`, `paidPlanName` and `paidUntil` (a dearer plan that was paid for until `paidUntil` after a move to a cheaper plan; both can be null).

#### `type Offer`, `type Offers` and `type Intervals`
`Offer` = what Paddle sells a plan for now: `cents`, `currency`, and an optional `trial` (`{interval: "day"|"week"|"month"|"year", frequency}`). The backend reads it from Paddle so the site never shows a price different from the checkout. `Offers` = a partial map plan -> interval -> `Offer`. `Intervals` = a partial map plan -> the intervals it can be bought for; a plan without a code of Paddle has none.

#### `type UsageCharge`
Use above the plan's credit, charged every week and before a cancel. Fields: `at`, `cents`, `status` (`"charged" | "waiting" | "failed" | "uncollectible" | "unsure"`), `reason` (`"week" | "cancel" | "end"`), `months` (how much of it belongs to each month), `refundedCents` (refunds and chargebacks in Paddle), `fromBalance` (paid from the balance, not the card).

#### `type Overage`
Where the account stands this month, in cents: `credit` (what the plan pays), `used`, `overage`, `reached`, `limit` (of the account, never under the games together), `gamesLimit`, `chargeable` (a paid subscription runs; without one the limits allow nothing), `byBalance` (no subscription at all: the balance pays what is above the plan, on Solo and above a plan that was given; missing in answers of an older server), `unpaid` (charges the card refused and chargebacks; nothing above the plan while it is more than 0), `takenBack` (the part of it that went back through the bank), `asking` (Paddle didn't answer a charge of it yet), `games` (`{id, name, limit}` per game).

#### `centsText(cents)`
`money(cents / 100)`. Example: `centsText(1250)` gives `"$12.50"`. Used by `components/billing/spend-limit.tsx`.

#### `centsOf(text)`
Turns what the user typed in a dollar field into whole cents. Empty or blank text counts as 0. A comma is treated as a dot (`"1,5"` -> 1.5). Returns null when it is not a finite number, is negative, or is over 100000 dollars. Otherwise `Math.round(value * 100)`. Example: `centsOf("2.5")` = 250, `centsOf("abc")` = null. Used by `spend-limit.tsx`.

#### `pausedNote`
A constant string: "Online purchases are paused for now. Contact us and we will set up {plan} for your account." Shown when payments are off and the admin wrote no note. `{plan}` is replaced by callers with `replaceAll` (the balance page uses "a balance"). Used by the checkout form, the balance page and the admin payments tab.

#### `type Billing`
A union. `{ enabled: false, note? }` — payments off; `note` is the admin's text for the checkout (empty or missing keeps `pausedNote`). `{ enabled: true, environment: "sandbox" | "production", clientToken, intervals (plan -> list of intervals sold), offers (null while Paddle could not be reached, so the site's own prices show), subscription (or null), otherSubscriptions (more that run next to it), charges, overage, balance }`. Always check `enabled` before reading the rest.

#### `type Balance`
Money paid ahead (Solo plan games spend it on regions above their plan). `cents` (under zero once use went past it), `stopRegionsCents` (regions above the free ones take no new rooms once it is down to this), `stopGameCents` (the game takes nothing new at this level; what runs ends with the rest), `amounts` (preset amounts), `minCents` and `maxCents` (any amount between can be typed), `topups` (`{at, cents, refundedCents}`), `gifts` (`{at, cents}`, given by the admin and paid by nobody).

#### `monthsInYear` (private)
Constant `10`. A year costs ten months (two come free). Only a guess for the time without a price of Paddle.

#### `buyable(plan, interval, intervals)`, `shownInterval(plan, wanted, intervals)`
Whether a plan can be bought for an interval: the free one always, and every one while `intervals` is null (payments are off, the list prices are all there is). `shownInterval` is the interval a card shows: a plan that isn't sold for a year keeps its month, and one that isn't sold at all, like a stopped plan somebody still has, has the price a month. `billing.test.ts` tests it.

#### `money(amount, currency = "USD")`
Formats with `Intl.NumberFormat("en-US", {style: "currency"})`. Whole numbers show no decimals, others show two (`minimumFractionDigits: amount % 1 === 0 ? 0 : 2`). Example: `money(12)` = `"$12"`, `money(12.5)` = `"$12.50"`.

#### `priceText(plan, interval, offers?)`
If Paddle's `offers[plan][interval]` exists, formats its cents and currency. Otherwise the price of the plan (`plan.cents`), a year as ten months. `plan` is a plan with its `id` and `cents`. Used by the cards of the landing, the plan picker and the checkout form.

#### `twelveMonthsText(plan, offers?)`
What a year would cost month by month (12 times the monthly price), shown struck through beside the yearly price. Uses the Paddle monthly offer if known, else twelve times `plan.cents`.

#### `trialText(trial)`
Returns `""` for no trial, else `for <frequency> <interval>` with an `s` added unless frequency is 1. Examples: `for 14 days`, `for 1 month`. English only.

#### `everyText(interval)`
`"per year"` or `"per month"`.

#### `dayText(iso)`
Formats an ISO date as `12 December 2026` using `en-GB` and time zone UTC. Returns `""` for null. Used by the subscription card and balance view.

### `Ansekai/frontend/src/lib/color.ts`: colors, and how well they can be read

Pure functions without imports. Outside a color is always a text like `#rrggbb` in small letters. Used by `components/ui/color-picker.tsx` and by the editor of the mails of a game (`app/dashboard/games/[gameId]/mail/[templateId]`).

#### `type Hsv`
`{ h, s, v }`: the hue from 0 to 360, the strength (saturation) and the light (value) from 0 to 1. This is how a hand picks a color in a field and on a line.

#### `isHex(text)`
True for `#` and six signs of `0-9` and `a-f`. Capital letters and the short form `#fff` are refused, make them small before.

#### `channels(hex)`, `light(hex)` (private)
Red, green and blue from 0 to 1, and the light a color really gives (the relative luminance of the web rules).

#### `fromHsv(hsv)` and `toHsv(hex)`
One way and the other. Grey has no hue and black no strength, both become 0. A text that is no color becomes black.

#### `contrast(one, other)`
How well one color can be read on the other, from 1 (not at all) to 21 (black on white). The server counts it the same way in `backend/src/game_mail/filling.cpp`, where it refuses words of a mail with a code that nobody can read.

#### `lettersOn(color)`
The color for letters on a color: the dark `#17151f` or white, whichever can be read better.

### `Ansekai/frontend/src/lib/countries.ts` — buyer countries

#### `countryCodes`
A readonly array (`as const`) of 246 ISO 3166 two-letter codes, sorted A to Z, the countries Paddle can take as the buyer's address. Paddle sells nearly everywhere; the few it cannot are left out: Cuba, Iran, North Korea and Syria (per the comment). Used by `guessCountry` and the checkout form's country list.

#### `guessCountry(): string`
Guesses the buyer's country from browser languages like `tr-TR`. It takes `navigator.languages` (or `[navigator.language]`), takes the part after the dash of each tag, upper-cases it, and picks the first tag that has such a part at all. Only that one region is then checked against `countryCodes`: if it is in the list it is returned, otherwise `"US"` (later languages are not tried). If there is no `navigator` (server rendering) or no tag has a region, it returns `"US"`. The buyer can still change it. Used by `app/dashboard/plans/checkout/checkout-form.tsx`. Edge case: a language tag without a region (`"en"`) gives nothing and falls to `"US"`.

### `Ansekai/frontend/src/lib/format.ts` — small display helpers

#### `tones` (private)
Seven pastel hex colors used for avatars.

#### `timeSteps` (private)
Units from year down to minute with their seconds (year 31536000, month 2592000, day 86400, hour 3600, minute 60).

#### `relativeTime` (private)
One `Intl.RelativeTimeFormat("en", {numeric: "auto"})`, giving words like "yesterday".

#### `playerName(player)`
`player.email`, or for a guest (no email) `Guest ` plus the first 8 characters of the id. Used by the data browser, plugin editor and users list.

#### `toneOf(text)`
Sums the character codes of the text and picks `tones[sum % 7]`. The same text always gets the same color. Used by list pages (loops, data, worlds, users, plugins, files).

#### `timeAgo(date)`
`"Never"` for null/empty. Otherwise computes seconds from now (negative = past) and finds the first step from `timeSteps` it is at least as large as, then formats `Math.round(seconds / size)` in that unit, e.g. "3 hours ago", "yesterday". Under a minute gives `"Just now"`. Future dates give "in 2 days" style text. Invalid date strings would give NaN comparisons and end in "Just now" (not handled specially).

#### `typeOf(value)`
Names a JSON value for game developers: array is `"list"`, null is `"null"`, object is `"object"`, string is `"text"`, others keep JS `typeof` (`number`, `boolean`...). Used by the data browser and `kumi/import.ts`.

#### `byteUnits` (private)
GB 1e9, MB 1e6, KB 1e3. Decimal units on purpose.

#### `bytes(value)`
Human size. Uses thousands so a megabyte matches the plan page. A value at or above 99.95 percent of a unit already reads as that unit (so 999.8 MB does not become "1000 MB"). Shows one decimal, with a trailing `.0` removed, and none at 100 or more of the unit. Under 1 KB gives `"<n> B"`. Examples: `bytes(1500000)` = `"1.5 MB"`, `bytes(500)` = `"500 B"`.

### `Ansekai/frontend/src/lib/hero.ts`: the scenes behind the headline of the landing

A scene is a picture and a video that starts on that very picture, with the colors of the words over it. Three come with the site, an admin adds others, hides them and sets their order on the Landing page of the admin side. This file turns what was saved into what the page draws. It has no React in it and no request: `app/page.tsx`, `components/site/hero-scene.tsx` and `app/[admin]/admin-hero.tsx` use it, `site-fetch.ts` takes a type from it.

#### Types `SceneFiles`, `Scene`
What the page needs. `SceneFiles` is a picture (`still`) and the videos that go with it (`src` and an optional `type`). `Scene`: `id`, `alt` (what it shows), `focus` (what stays in sight when the window is narrower than the picture, in percent from the left), `colors` (`sky` behind the picture until it is there, `shade` behind the words, `title`, `text`), `wide`, and `tall` or null.

#### Types `SavedScene`, `HeroOrder`, `SavedHero`
What the server keeps. A `SavedScene` has an `id` and `shown`; one that an admin added also has `words` (`light` or `dark`), `sky`, `focus`, `alt` in both languages and the ids of its files: `wide`, `wideStill`, and `tall` with `tallStill` when it has an upright version. `HeroOrder` is `turn` (one after the other) or `random`. `SavedHero` is `{ order, scenes }`, both optional: it is empty while the admin changed nothing.

#### `heroTall`
`(max-width: 44rem) and (orientation: portrait)`: the windows that get the upright files.

#### `light`, `dark`, `builtIn` (private), `builtInScenes`
`light` and `dark` are the two sets of colors for the words over an added scene. `builtIn` holds the scenes of the site with their texts in both languages and colors made for each: `fjord` (a harbor under northern lights), `valley` (a castle, a ship, a race track and a rocket in the snow) and `cave` (an ice cave at sunrise). Their files are in `public/landing/hero/`, named `<id>-wide` and `<id>-tall`. `builtInScenes` is the list of their ids.

#### `isId(value)`, `fileOf(id)`, `sceneOf(saved, language)` (private)
`sceneOf` makes a `Scene` of a `SavedScene`. For one of the site the paths follow from the id: the picture is a WebP, the wide video comes as AV1 (`.av1.mp4`) and as H.264, the upright one as H.264. For an added one every file is `/api/site/hero?id=<id>`. The server only keeps scenes that are whole, but these values go into the page as they are, so they are looked at once more: an id that isn't a UUID or a `sky` that isn't `#` and six hex letters gives null. `focus` is kept between 0 and 100. A missing text falls back to the other language.

#### `savedScenes(hero)`
Every scene the admin can pick from, in the saved order. A scene of the site that this version no longer has is left out. One that came with an update stands at the end, shown while nothing was saved yet and hidden once the admin made a choice of its own.

#### `heroScenes(hero, language)`
The scenes a visitor may see: the shown ones, as `Scene`. There is always one, the first of the site when nothing else is left. Caller: `app/page.tsx`.

#### `sceneToShow(saved, language)`
One saved scene as `Scene`, or null. The admin side uses it for its previews, also for a scene that is hidden.

#### `heroStyle(scenes)`
CSS as text. Which scene is on is the attribute `data-hero` of the section, and for each scene there are two rules: the variables `--hero-sky`, `--hero-shade`, `--hero-title`, `--hero-text` and `--hero-focus`, and the one that shows its `<picture data-scene>`. The first scene also counts while the section has no `data-hero`, that is for who has no scripts.

#### `heroPick(scenes, order)`
A script as text. It runs in the section it stands in before anything of it is drawn:

1. It reads the last scene of this tab from `sessionStorage` (`hero`). No cookie is set. A browser that blocks the storage starts from the beginning each time.
2. With `turn` it takes the next one of the list, with `random` any one but the last.
3. It stores the id, writes it into `data-hero` of the section and adds a `<link rel="preload">` with high priority for the picture of that scene, the upright one when `heroTall` matches. The pictures of the others are never loaded.

The list goes into the script as JSON with every `<` escaped, so no value can close the script.

### `Ansekai/frontend/src/lib/i18n.ts` — texts of the site in English and Turkish

A large data file. It holds every text outside the landing page for the two languages. The landing page texts live elsewhere (`landing.ts`).

#### `type Language`
`"en" | "tr"`.

#### `languages`
`[{id: "en", label: "English"}, {id: "tr", label: "Türkçe"}]`, for language pickers (the setup wizard).

#### `english` (private constant)
The English dictionary object. Its top-level sections:
- `login` — the sign-in and sign-up form: `errors` (a map from backend error codes such as `invalid_credentials`, `email_taken`, `rate_limited`, `wrong_code` to messages), `tabs`, labels, `legalNames` (terms, privacy, refunds), pre-registration texts (`pre*`), the second step (authenticator app code, TOTP) texts `second*`, the email code step `code*`, and forgot-password texts.
- `setup` — the first-run setup wizard: language, admin account, email verification, access mode (`local` or `public`), landing page switch, unlimited switch, main or node role, joining a network with a code (`joinCode`, the errors `invalid_code`, `wrong_join_code`, `main_unreachable`, `name_removed`, `protocol_unsupported`), `members`, `region`, the setup code (`setupToken`, `setupTokenHint`, the error `wrong_setup_token`).
- `admin` — the admin panel, the largest section. It has texts for: admin email change (`adminEmail*`), payments and Paddle (`payments*`, `prices*`, `trial*`, `planRequestsSwitch`), metrics (`metrics*`), the second factor (`second*`), alerts (`alerts*`), legal details (`legal*`), server name and region, join codes (`addServer*`, `code*`, `codeErrors`), new shared keys (`renew*`), the databases of the servers (`database*`), the login of ScyllaDB (`scylla*`), calls between members (`transport*`, `transports` map of `[name, description]` pairs for tcp, quic, http), members (`roles`, `statuses`), users and holds (`userStatuses`, `holdTitle`, `holdText`), stats, docs (`docsWords`), rollouts of releases (`rollout*`), removing servers, landing and access switches, the videos behind the headline of the landing (`hero`), pre-registrations (`preWords`), plan requests (`planRequestWords`), gift plans (`gift*`), revenue (`revenueWords`), operations (`operationWords`), incidents (`incidentWords`), and the landing editor: `fields` (label for each landing-editor field, a map) and `sections` (label for each landing section, such as hero, pricing, faq, footer; includes the names "Tsunagi" and "Kura").
- `lost` — the 404 and error pages: titles, texts, and the link cards (home, panel, docs, retry).
- `cookies` — the cookie banner (only sign-in cookies, no tracking).
- `connect` — the OAuth consent page: title with `{app}`, `groups`, texts, and `scopes`, a map from scope names (`games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `data:read`, `data:write`, `players:read`, `players:write`, `metrics:read`, `logs:read`) to plain-words descriptions.
- `dashboard` — the panel shell: nav names (games, plan, balance, account, admin, sign out), banners for locked games and failed payments (`gamesLocked`, `gamesLockedPayment`, `paymentFailed`, `payAgain`, `gameLocked`, `keepOpen`, `keepOpenFailed`), and the hold texts `suspended`, `until`, `forGood`.

Placeholders: texts use `{name}`-style markers (`{app}`, `{email}`, `{count}`, `{until}`, `{date}`, `{terms}`, `{privacy}`, `{calls}`, `{average}`). The i18n file does not replace them; the component that shows the text must do it (for example with `replaceAll`).

Maps that are indexed by strings at runtime are written `as Record<string, string>` (or `Record<string, [string, string]>`). That widens the type so a lookup with a variable key compiles. Examples: `trialUnits` (day, week, month, year -> singular/plural pair), `priceIntervals`, `roles`, `statuses`, `userStatuses`, `holdTitle`, `rolloutStates`, `rolloutMember`, `rolloutProgress`, `setupErrors`, `transports`, `fields`, `sections`, `connect.scopes`.

#### `type Dictionary`
`typeof english`. The shape of every language. Because the Turkish object is typed as `Dictionary`, the compiler fails if Turkish is missing a key or has an extra one. So English is the master.

#### `turkish` (private constant)
The Turkish dictionary, same shape as `english`. Typed `Dictionary`.

#### `dictionaries`
`Record<Language, Dictionary>` = `{ en: english, tr: turkish }`. The only way outside code reaches the texts. Used like `dictionaries[site.language].login` in `app/login/page.tsx`, `app/dashboard/layout.tsx` and the game layout (`.dashboard`), `app/setup/setup-form.tsx`, the admin panel, and `components/site/use-language.ts`.

#### `isLanguage(value): value is Language`
Type guard: true only for `"en"` or `"tr"`. Used by `site-fetch.ts` (fall back to `"en"` for a bad value) and `use-language.ts`, which gives the words to the 404 and the error pages (`.lost`).

### `Ansekai/frontend/src/lib/initials.ts` — letters for an avatar

#### `initials(name, email)`
Uses `name`, or the email if the name is empty. Splits on whitespace, `@`, `.`, `_` and `-`, dropping empty pieces. With two or more pieces it takes the first letter of the first two; with one piece the first two letters of it; with none it gives `"?"`. Upper-cases the result. Examples: `initials("Ada Lovelace", "")` = `"AL"`, `initials("", "bob@example.com")` = `"BE"`, `initials("", "")` = `"?"`. Used by `app/dashboard/layout.tsx` and `account/profile-card.tsx`.

### `Ansekai/frontend/src/lib/known-apps.ts` — logos of AI apps

Shows which app is connecting on the consent page and in "Connected apps". The icons come from Lobe Icons 1.104.0 (MIT) and, for Zed, JetBrains, Raycast and Warp, Simple Icons 16.39.0 (CC0). The marks belong to their companies. A program that sends `logo_uri` when it registers shows its own logo; the others get a letter.

#### `type KnownApp`
`{ name, color, svg }`. `svg` holds the shapes of a 24 by 24 icon; they take the color of the text.

#### `apps` (private array)
52 entries, each `KnownApp` plus a `match` regular expression (case-insensitive). The first match wins, so a longer name comes before the shorter one it contains: "Claude Code" before "Claude", "Gemini CLI" and "Antigravity" before "Gemini", "GitHub Copilot" before "Copilot". Some entries match more than one name: Claude also matches "anthropic", ChatGPT matches "openai", GitHub Copilot matches "vs code", Windsurf matches "codeium", Le Chat matches "mistral", Grok matches "xai", Kimi matches "moonshot", JetBrains matches intellij, pycharm, webstorm, rider and clion, MCP matches "model context protocol". `Make` only matches `make.com` or the exact word `make`. The list in order: Claude Code, Claude, Codex, ChatGPT, Gemini CLI, Antigravity, Gemini, GitHub Copilot, Copilot, Cursor, Windsurf, Zed, Junie, JetBrains, Cline, Roo Code, Kilo Code, Goose, Amp, OpenCode, Kiro, Trae, Qoder, CodeBuddy, OpenHands, Devin, Lovable, v0, Replit, Perplexity, Le Chat, Grok, Meta AI, DeepSeek, Kimi, Qwen, Manus, Poe, LM Studio, Ollama, Cherry Studio, Open WebUI, OpenClaw, Raycast, Warp, n8n, Make, Notion, Figma, Smithery, Glama, MCP.

#### `knownApp(name): KnownApp | null`
Returns the first app whose `match` tests true on the name, or null. Used by `components/ui/app-mark.tsx`. The regexes have no `g` flag, so `test` has no stored state and is safe to reuse.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `monthsInYear` (billing.ts) | 10 | A year is priced as ten months while Paddle has no price for it. |
| `centsOf` upper limit | 100000 dollars | Bigger typed amounts give null. |
| `pausedNote` | "Online purchases are paused..." | Default checkout text when payments are off. |
| `contrast` (color.ts) | 1 to 21 | Not to read at all, up to black on white. |
| `countryCodes` | 246 codes | Allowed buyer countries; Cuba, Iran, North Korea, Syria are left out. |
| `guessCountry` fallback | `"US"` | Used when no region can be read from the browser. |
| `tones` (format.ts) | 7 colors | Avatar background colors. |
| `timeSteps` | year, month, day, hour, minute | Units `timeAgo` can use. |
| `byteUnits` | GB 1e9, MB 1e6, KB 1e3 | Decimal sizes for `bytes`. |
| `bytes` rounding edge | 0.9995 of a unit | Under it stays in the smaller unit. |
| `heroTall` | `(max-width: 44rem) and (orientation: portrait)` | Windows that get the upright files of a scene. |
| `builtInScenes` | fjord, valley, cave | Scenes that come with the site. |
| `languages` | en, tr | Supported site languages. |
| `getOAuthRequest` id pattern | `/^[0-9a-f-]{36}$/` | Only UUID-shaped ids go to the backend. |
| `getGame` redirect | 503 -> `/dashboard/games/<id>/down` | Page for a game whose server is down. |
| fetch cache mode | `"no-store"` | Every backend call in auth.ts skips Next's cache. |

## Things that bite

- `auth.ts` is `server-only`. Never import it from a `"use client"` file. Import only its **types** into client code with `import type`, as `billing.ts` does for `Billing`.
- The fetchers behave differently on failure. `getCurrentUser`, `getBilling`, `getPlanRequest` swallow every error and give a safe default. `getGames` and `getGame` throw on non-OK. `getRegions` returns an empty value on non-OK but throws on a network error. `getOAuthRequest` returns null on non-OK but throws on a network error. A failing backend can therefore look like "logged out" or "payments off".
- `getGame` calls `redirect()` on 503. It throws internally, so do not wrap it in a `try/catch` that swallows the error.
- `getBilling` returning `{enabled: false}` on an error means a temporary backend problem shows the "payments are paused" text.
- `Billing` is a union: check `billing.enabled` first. `offers` can be null even when enabled (Paddle unreachable); the helpers (`priceText`, `twelveMonthsText`) then use the price of the plan.
- Prices shown by the site must match the checkout: use `priceText` with the live `offers`. What a subscription costs is in the subscription itself (`cents`), never in what the plan is sold for now.
- `color.ts` expects a checked color. `contrast` and `lettersOn` give nonsense for a text like `red`, ask `isHex` first when a person typed it.
- `contrast` and `lettersOn` are also on the server (`contrast` and `letters_on` in `filling.cpp`). Change both sides.
- `i18n.ts`: `turkish` is typed `Dictionary`, so adding a key to `english` without adding it to `turkish` (or the reverse) is a compile error. That is on purpose.
- `{placeholders}` in texts are not filled in by i18n. Forgetting `replaceAll` shows the raw `{count}`.
- Notice texts about balance or regions are intentionally English only (global users), see the product notes; do not translate them without asking.
- `timeAgo` and `dayText` are English only (`Intl` locale `"en"` and `"en-GB"`). `dayText` uses UTC, so a date near midnight can read as the neighbouring day in the user's time zone.
- `toneOf` and `initials` are pure. `timeAgo` reads the current time, so it gives different text on server and browser if rendered on both (possible hydration mismatch for text near a boundary).
- `hero.ts`: `heroPick` finds its section with `document.currentScript.parentElement`, so the script must be a direct child of the section. It only runs with a full page load; a move inside the site shows the first scene.
- `hero.ts`: the name of a scene of the site is only small letters, the server and `savedScenes` tell it apart from the UUID of an added one by that.
- `known-apps.ts` order matters: put a more specific name before the general one it contains. Also keep each regex free of the `g` flag.
- The icons are third-party marks with licenses; keep the header comment (source and license) when editing.

## How to change it

1. **Add a new text to the panel.** Add the key under the right section in `english` in `i18n.ts`, then add the same key in `turkish` (the compiler tells you if you forget). Read it in the component with `dictionaries[language].<section>.<key>` (or through the `words` prop its page passes). If you look it up with a variable key, make the map `as Record<string, string>`.
2. **Add a new language.** In `i18n.ts` extend `Language`, `languages` and `isLanguage`, add a new full object typed `Dictionary`, and register it in `dictionaries`. Then check `site-fetch.ts` and `components/site/use-language.ts` (they use `isLanguage`) and the setup form that lists `languages`.
3. **Add a new backend fetcher.** In `auth.ts` add an exported async function that uses `backendUrl`, `await backendRequest()` for headers and `cache: "no-store"`. Decide on failure behavior (null, default, or throw) and write the answer type above it. Put the type of the answer next to it with the others.
4. **Add a new billing helper or field.** Put the type in `billing.ts` (inside the `enabled: true` branch of `Billing` if it only exists when payments are on), keep functions pure, and use `money()` for any currency text so formatting stays the same.
5. **Add a scene that comes with the site.** Put `<id>-wide.webp`, `<id>-wide.av1.mp4`, `<id>-wide.mp4`, `<id>-tall.webp` and `<id>-tall.mp4` into `public/landing/hero/`. The wide picture and the AV1 video are 2560x1440, the wide H.264 video 1920x1080, the upright files 720x1280. The first frame of each video has to be its picture. Add the id (small letters, 20 at most) with its texts and colors to `builtIn` in `hero.ts`, and its name to `admin.hero.names` in both dictionaries of `i18n.ts`. The server needs no change. A site whose admin already saved a list has the new one at the end, hidden.
6. **Add a new known AI app.** In `known-apps.ts` add `{ name, match, color, svg }` to `apps`. Use a 24 by 24 icon path (no outer `<svg>`), place it before any entry whose regex could also match its name, and note the icon source and license in the header comment if it is new.
7. **Add a buyer country.** Add its ISO code to `countryCodes` in `countries.ts` in alphabetical position; `guessCountry` and the checkout list pick it up. The checkout form owns the country display names (check `checkout-form.tsx`).
