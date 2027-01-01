# frontend-app-login — part 1: the sign in page (page.tsx and auth-form.tsx)

## What this part is

Ansekai is the game backend platform. Its web panel (the "frontend") is a Next.js app. This module is the `/login` page of that panel. It is the one page where a person signs in, creates an account, asks for a new password, or types a second-factor code.

The folder `Ansekai/frontend/src/app/login` has four files. `page.tsx` is a server component: it runs on the server, checks if you are already signed in, reads the site settings and hands words and flags to the form. `auth-form.tsx` is a client component (`"use client"`): it runs in the browser and holds all the form logic. `second-step.tsx` holds the six code boxes and the 30-second window of the second-factor step. `login.module.css` is the CSS module for both (see the Files section).

The form never talks to the database. It only calls the backend auth routes with `fetch` (`/api/auth/...`) and follows the answer. All texts come from the dictionary `words` (`Dictionary["login"]` in `@/lib/i18n`, English and Turkish), so this file has almost no hard-coded text.

## How it works from start to finish

```
browser GET /login?next=...&error=...&second=...
   |
   v
LoginPage (server)
   |- <Suspense> LeaveIfSignedIn  -> getCurrentUser(); if signed in: redirect(safeReturn(next) ?? "/dashboard")
   |- <Logo>
   '- <Suspense> Form -> getSite() -> <AuthForm words mascot signUpOpen preRegistration>
                                          |
                          step = "form" (tabs: sign in / sign up, Google link, email+password)
                               | POST /api/auth/login  or  /api/auth/register
                               |
     answer has secondFactor ----> step "second" --> POST /api/auth/login/second
     answer has code (a mail) ---> step "code"   --> POST {login|register}/code
     status 202 (pre-registration)-> "waiting" card
     response.ok ----------------> irisNavigate(takeReturn() ?? "/dashboard")

   "Forgot password": step "forgot" -> POST /api/auth/forgot -> step "reset" -> POST /api/auth/reset
```

Words used here:
- **Ticket**: a token the backend gives after a step that mailed a code. You send it back together with the code so the backend knows which attempt the code belongs to.
- **Second factor**: an extra code from an authenticator app, for accounts that have one (admin with an app).
- **Pre-registration**: a site mode where sign up only leaves a request; no session is made until it is approved.
- **Iris**: the page transition animation of the panel. `irisNavigate` leaves the page from code, like a clicked link.

Order of events in the browser:
1. The component reads the query string: `error` (a code from a failed Google sign in), `second` (a 64-hex ticket when Google sends an account with an authenticator app back here), `next` (where to go after signing in).
2. An effect saves `next` in `sessionStorage` (if it passes `safeReturn`). Another effect removes the ticket from the address bar.
3. The user fills the form; `submit` calls `send`. `send` decides the next step from the answer.
4. On success `irisNavigate` goes to the saved return address or `/dashboard`.

## Files

### `Ansekai/frontend/src/app/login/page.tsx` — server page: guard, settings, layout

A server component. It sets the page title, redirects signed-in users, and renders the layout (header with logo, main with the form). The pieces that need data are inside `<Suspense>` so the shell can show first.

#### `metadata`
Exported constant of type `Metadata`. Title is the fixed string `"Sign in · Ansekai"` (not translated). Next.js reads it.

#### `LeaveIfSignedIn({ searchParams })` (private async component)
Takes `searchParams` as a Promise (Next.js style in this version). Calls `getCurrentUser()` from `@/lib/auth`. If a user exists it calls `redirect(...)` to `safeReturn(next) ?? "/dashboard"`. Otherwise returns `null` (renders nothing). Why: a person with a valid session has nothing to do on the login page, and a program (like an OAuth/MCP client) that sent the user to sign in gets them on to its consent page. Called only by `LoginPage`. Side effect: reads the session (cookie/backend call inside `getCurrentUser`). Edge case: `next` that does not match the safe pattern is ignored, so it goes to `/dashboard`.

#### `Form()` (private async component)
Calls `getSite()` from `@/lib/site` and renders `AuthForm` with: `words = dictionaries[site.language].login`, `mascot = pictureAlt[site.language].dragon`, `signUpOpen = site.signUp`, `preRegistration = Boolean(site.preRegistration)`. Why: the language and whether sign up is open are settings of this server (the setup wizard / admin settings), not decided by the browser. Called only by `LoginPage`.

#### `LoginPage({ searchParams })` (default export)
The page. Typed with `PageProps<"/login">`; it casts `searchParams` to `Promise<{ next?: string }>`. Renders a `div.page` with: a `Suspense` (fallback `null`) around `LeaveIfSignedIn`; a `header` with `<Logo href="/" />`; a `main` with a `Suspense` around `Form`, whose fallback is an empty `div.card` so the card shape does not jump. No side effects of its own.

### `Ansekai/frontend/src/app/login/auth-form.tsx` — the whole sign in / sign up / reset / code form

A client component. State lives in React `useState`. One card shows one of these views, chosen by `waitingFor` and `step`:
- `waitingFor` set: the "request received" card (pre-registration done).
- `step === "forgot"`: ask for the email to send a reset code.
- `step === "second"`: type the authenticator app code in six boxes, or a recovery code when `recovery` is on.
- `step === "code"` or `"reset"`: type the mailed code (reset also asks the new password).
- otherwise (`"form"`): tabs, Google button, and the email/password form.

Imports worth knowing: `LegalLinks` (turns names in a text into links to the legal pages), `irisNavigate` (page transition), `returnKey`, `safeReturn`, `takeReturn` from `@/lib/return-to`, `cameFrom` from `@/lib/came-from` (the label of the link, it goes along with a sign up and to Google), `Image` (the mascot), `useSearchParams`, and `CodeBoxes`, `CodeWindow` from `./second-step`.

#### `type Mode`
`"signin" | "signup"`. Which tab of the first step is active.

#### `type Step`
`"form" | "code" | "forgot" | "reset" | "second"`. Which view is shown. A sign in and a sign up wait for a mailed `code`; a new password asks for the email first (`forgot`) and then `reset`; an admin with an app gives its code at `second`.

#### `type Answer`
Shape of what the auth routes answer: `{ error?: string; code?: { ticket, email }; secondFactor?: { ticket } } | null`. `null` when the body is not JSON.

#### `AuthForm({ words, mascot, signUpOpen, preRegistration })` (exported component)
Props: `words` is the translated login dictionary; `mascot` says what the picture shows, for people who don't see it; `signUpOpen` enables the sign up tab; `preRegistration` changes texts and the sign up flow. Only `page.tsx` (`Form`) uses it.

Values computed at the top of the render:
- `redirectError`: the `error` query value. If it is set and not `pre_registration_pending`, the initial `error` state is `words.errors[redirectError] ?? words.fallback`.
- `secondFromGoogle`: the `second` query value if it is exactly 64 lowercase hex characters, otherwise `""`. If set, the form starts at step `second` with that value as the ticket.
- `waitingFromGoogle`: true when `error` is `pre_registration_pending` (a Google sign up that only left a request). Shows a notice on the first step instead of an error.
- `invited`: the game jam and its code out of the return address (`invitation`, from `next` or from what is kept), or `null`. A sign up sends both along with the mailed code, the link to Google has them in its query. The backend then makes the account at once, also with pre-registration on.
- `waitlist`: pre-registration is on and nobody is `invited`. Only then the form speaks of a request.

State variables: `mode`, `displayName`, `email`, `password`, `showPassword`, `pending` (a request is in flight), `typingPassword` (password input focused; used for the mascot), `error`, `waitingFor` (email of a pre-registration that just went in), `step`, `ticket`, `codeFor` (email the code was sent to), `code`, `notice` (a green info line), `accepted` (terms checkbox), `recovery` (the second step takes a recovery code instead of the app code).

Effects:
- Effect 1 (depends on `searchParams`): `safeReturn(searchParams.get("next"))`; if valid, stores it in `sessionStorage` under `returnKey` (in try/catch, storage may be blocked). Why in storage: the sign in may go through Google and come back, losing the query string.
- Effect 2 (depends on `secondFromGoogle`): if a ticket came in the URL, `history.replaceState` removes the query so the ticket does not stay in the address bar.

Derived: `signingUp = mode === "signup"`; `firstPath` is `/api/auth/register` when signing up, else `/api/auth/login`.

#### `changeMode(next)`
Sets `mode` and clears `error`. Used by the two tabs and by the "back" button of the waiting card.

#### `changeStep(next)`
Sets `step`, clears `error` and `notice`, clears `code`, turns `recovery` off. Used by the back / forgot buttons and by `send` for the 202 case.

#### `send(path, body, codeStep = "code")` (async, returns boolean)
The one place that talks to the backend. Sets `pending`, clears `error` and `notice`, POSTs JSON to `path`. The answer is parsed with `.json().catch(() => null)`. Then, in this order:
1. `answer.secondFactor`: store its ticket, go to step `second`, clear the code, stop pending, return `true`.
2. `answer.code`: store ticket, store `codeFor = answer.code.email`, go to `codeStep` (`"code"` by default, `"reset"` for forgot, `"second"` when called from the second step), return `true`.
3. HTTP 202: this is the pre-registration case. Sets `waitingFor` to `codeFor || email`, clears the password, `changeStep("form")`, return `true`.
4. `response.ok`: on the second step the code of the app is remembered as used (`spendCode` of `@/lib/app-code`, the admin side knows it then), and `irisNavigate(takeReturn() ?? "/dashboard")`, return `true`. `pending` stays true on purpose, the page is leaving.
5. Otherwise an error: a local map `second` turns `wrong_code` and `code_expired` into `words.secondWrong` / `words.secondExpired`, but only when `step === "second"` (an app code is not in a mail). Else `words.errors[answer.error]`, else `words.fallback`. On the `second` step with `recovery` off the code is then cleared, so the six boxes are empty for the next code (a recovery code stays, so a typo can be fixed).
A network failure (`fetch` throws) sets `words.offline`. At the end sets `pending` false and returns `false`.
Called by `submit`, `submitCode`, `submitForgot`, `sendAgain`.

#### `submit(event)`
Handler of the first form. `preventDefault`, clears `code`, sends `{ email, password, displayName }` to `firstPath`, plus `acceptTerms: accepted` only when signing up. Note that `displayName` is sent also on sign in (the backend gets it but only a sign up needs it; (unclear: whether the login route ignores it)).

#### `submitCode(event)`
Handler for the code views. By step: `second` posts `{ ticket, code }` to `/api/auth/login/second` (codeStep `"second"`); `reset` posts `{ ticket, code, password }` to `/api/auth/reset`; otherwise posts `{ ticket, code }` to `${firstPath}/code` (so `/api/auth/login/code` or `/api/auth/register/code`, depending on the tab still selected).

#### `submitForgot(event)`
Clears the password, posts `{ email }` to `/api/auth/forgot` with next step `"reset"`.

#### `sendAgain()` (async)
"Send a new code". In `reset` it repeats the forgot call; otherwise it repeats the first step (login or register with the same fields). A new ticket comes with the new code. If `send` returned true it clears the code and shows `words.codeSentAgain`. Caveat: if the repeat leads to a different step (for example `second`), the notice is still set; `send` clears it first, but it is set again after.

#### `passwordField(fresh)` (inner render helper)
Returns the password label+input+show/hide button. `fresh` true means a new password: `autoComplete="new-password"`, `minLength=8`, placeholder `words.newPassword`; otherwise `current-password` and `words.yourPassword`. `maxLength` is 128 in both. Focus/blur toggle `typingPassword`. The button toggles `showPassword` (`aria-pressed`).

#### `errorLine` (inner JSX constant)
A `<p role="alert">` showing `error`. It has `key={error}` so a new message remounts the element and replays its CSS animation (assumed from the key; (unclear: the animation lives in the css)).

#### The returned JSX
- The mascot `Image` (`/characters/dragon.webp`, 720x900, `priority`, its alt text is the prop `mascot`, which `page.tsx` takes from `pictureAlt` in the language of the site). Classes: `ducked` when `typingPassword && !showPassword` (mascot hides while a hidden password is typed), `hopping` when `pending`.
- The card, one of five views as listed above. The waiting card shows a check icon, `preDoneTitle`, `preDoneText` with `{email}` replaced, and a button `preBack` that clears `waitingFor` and goes to the sign in tab.
- Mailed code views: the input `pattern="[0-9 ]{6,7}"`, `maxLength=7`, numeric. Buttons: send, "again" (disabled while pending), and "back" (goes to `forgot` from `reset`, otherwise to `form`).
- The `second` view: title `words.secondTitle`; a lavender `.from` row with an icon and two lines: a phone icon, `secondOpen` and `secondApps` (small) plus `CodeWindow` (label `secondLeft`) on the right, or in recovery mode a key icon, `secondRecovery` and `secondRecoveryText` and no window. Under it `CodeBoxes` (label `secondDigits`, `disabled` while pending, `onFull` sends at once), or in recovery mode a text field labelled `secondRecovery` (`maxLength=24`, `autoComplete="off"`, placeholder `abcd-ef12-3456-7890`, `autoFocus`). Then the error line, a submit button `words.signIn` (`words.wait` while pending), and a `.links` row with "back" (to `form`) and a toggle `secondUseRecovery` / `secondUseApp` that flips `recovery` and clears the code and the error. No "again" button here. The `forgot` view has an email input (`type="email"`), a send button and a "back" button to `form`. `Site` (the type of `getSite()`) is defined in `lib/site-fetch.ts` and re-exported by `lib/site.ts`.
- First step: title (pre-registration title, join title or "welcome back"), the Google notice, the tabs (`role="group"`; the sign up tab is `disabled` with a tooltip `closedSignUp` when `signUpOpen` is false; its label is `preRegister` or `create`), a plain `<a href="/api/auth/google">`, with `?jam=&jamCode=` for who is `invited` (a full page navigation, because the backend redirects to Google), the terms text with `LegalLinks`, a divider, then the form: optional hint (pre-registration), a collapsible name field (`data-open={signingUp}`, `tabIndex` -1 when closed so it cannot be focused), email (type `email` on sign up, `text` on sign in, because sign in accepts an email or a user name, label `emailOrName`), password, a "forgot" link (sign in only), the terms checkbox (sign up only, `required`), the error line, and the submit button.

### `Ansekai/frontend/src/app/login/second-step.tsx` — six code boxes and the 30-second window

A client component file (`"use client"`) with the two pieces of the `second` step that draw something more than an input. `auth-form.tsx` imports both. Styles come from `login.module.css`.

#### `CodeBoxes({ value, label, disabled, focus, onChange, onFull })` (exported component)
Six boxes drawn over one real input. Props: `value` is the code so far (`code` of the form), `label` is the `aria-label` of the input (`words.secondDigits`), `disabled` is `pending`, `focus` (true by default) lets the boxes take the focus, the unlock screen of the admin side turns it off because the password comes first, `onChange` gets the new code, `onFull` gets the code when it has six digits. Inner state: `focused` (the input has focus).
- The input (`.boxInput`) lies over the boxes with `position: absolute`, transparent and `opacity: 0`, so a tap anywhere on the boxes types into it. It has `type="text"`, `name="code"`, `inputMode="numeric"` (number keyboard on phones), `autoComplete="one-time-code"` (the code the phone suggests), `maxLength={6}`, `required`, `autoFocus`. Typing, a paste and a suggested code all land in it; the boxes only draw it.
- Every change keeps only digits and the first six (`replace(/\D/g, "").slice(0, 6)`), calls `onChange`, and at six digits calls `onFull` right away. `auth-form.tsx` passes an `onFull` that posts `{ ticket, code }` to `/api/auth/login/second` with `send` (codeStep `"second"`), so the user does not press the button.
- Box classes: `.box` always, `.boxFilled` for a box that holds a digit, `.boxCurrent` for the next empty box while the input has focus (a ring plus a blinking caret drawn with `::after`). The boxes are `aria-hidden`; screen readers see only the input.
- Edge case: a seventh digit or letters are dropped. A paste of `123 456` becomes `123456` and sends at once.

#### `CodeWindow({ label })` (exported component)
A small ring with the seconds the code in the authenticator app still has. TOTP codes change every 30 seconds by the clock, so it counts `30 - (floor(now / 1000) % 30)` from the device clock. Inner state: `left` (null before the first tick, so the server render shows a full ring and no number). An effect ticks at once and then every 250 ms with `setInterval`, and clears the timer on unmount. The ring is two SVG circles of radius 15 (length 94.25 = 2π·15): a white track and a `var(--brand)` arc whose `strokeDashoffset` is `94.25 * (1 - left / 30)`. The span has `role="timer"` and `aria-label={label}` (`words.secondLeft`). Caveat: it trusts the device clock; a phone and a computer whose clocks differ show different windows, and the backend may accept a code of the window before or after (unclear: the drift the backend allows is not in this file).

### `Ansekai/frontend/src/app/login/login.module.css` — styles of the login page

One line: the CSS module with the page layout, header/main, mascot and its ducked/hopping animations, card, title, tabs, Google button, divider, form fields, password box, error, collapse, submit, code input, links, forgot, accept (terms checkbox), terms, hint, notice and the done card. The second step adds `.from` (the lavender row), `.window` (the ring, rotated -90deg so it starts at the top), `.boxes`, `.box`, `.boxFilled`, `.boxCurrent` (ring and blinking caret, `@keyframes caret`) and `.boxInput` (the transparent input over the boxes, `font-size: 16px` so iOS does not zoom); under `prefers-reduced-motion` the box and ring transitions and the caret blink are off. (Not read in full for this part; class names were listed from the file.)

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `returnKey` | `"ansekai-return"` | sessionStorage key that keeps the return address (from `@/lib/return-to`) |
| safe return patterns | `^/connect\?request=[0-9a-f-]{36}$`, `/jam/<name>` with or without `?code=`, `/dashboard/jams` with or without `?jam=` and `&code=` | only the consent page of a program, the page of a game jam and the game jams of the panel may be a return address |
| `second` query pattern | `^[0-9a-f]{64}$` | what a valid Google second-factor ticket looks like |
| password length | min 8 (new password), max 128 | input attributes only |
| mailed code | `[0-9A-Za-z \-]{8,10}`, max 10 chars | eight letters and digits, a space or a dash in between, e.g. `K7QM 4TXP` |
| second code | 6 digits in `CodeBoxes`, max 24 chars as a recovery code | authenticator code or recovery code |
| TOTP window | 30 s, ticks every 250 ms | what `CodeWindow` counts, from the device clock |
| display name | max 80 | input attribute |
| default destination | `/dashboard` | after sign in with no return address |
| `/api/auth/login`, `/register` | first step | `+ /code` for the mailed code |
| `/api/auth/login/second` | second factor | |
| `/api/auth/forgot`, `/api/auth/reset` | password reset | |
| `/api/auth/google` | Google sign in | plain link |
| `site.signUp`, `site.preRegistration`, `site.language` | from `getSite()` | open/closed sign up, pre-registration mode, language |

## Things that bite

- The limits above are only browser attributes. The backend must check them too; this module cannot be trusted as a gate.
- `safeReturn` is the guard against open redirects. Never loosen it, never navigate to an unchecked `next`.
- `send` leaves `pending` true after a successful navigation on purpose. If you add code after `irisNavigate`, remember that.
- The 202 branch relies on `codeFor || email` for the shown email; on a direct sign up `codeFor` may be empty, so `email` is used.
- `step`-dependent error mapping: `wrong_code` text differs on the `second` step. A new step that reuses `send` must be considered there.
- `CodeBoxes` sends by itself at the sixth digit. A wrong code clears the boxes, so each try needs six new digits; with `pending` the input is disabled, so a second send can't start while one is in flight.
- `CodeWindow` uses the device clock, not the server's. A wrong clock shows a wrong count but changes nothing that is sent.
- A ticket in the URL (`second`) is removed by `replaceState`, but it is read first during render; keep that order.
- `sessionStorage` can throw (private mode); both reads and writes are in try/catch. Keep that.
- Words with `{email}` are replaced with `String.replace` on the first occurrence only.
- The sign up tab text: with pre-registration the label and button change, and the backend answers 202 instead of a session. Not for who came with the code of a game jam (`waitlist`).
- `useSearchParams` in a client component needs the parent `Suspense`, which `page.tsx` provides.
- `Image` is `priority`, its `alt` comes from the server page with the words.
- This Next.js version differs from the usual one (see `Ansekai/frontend/AGENTS.md`): `searchParams` is a Promise and `PageProps<"/login">` is used; read `node_modules/next/dist/docs/` before changing page conventions.

## How to change it

1. **Add a new text**: add the key in both `english.login` and `turkish.login` in `Ansekai/frontend/src/lib/i18n.ts` (the type `Dictionary` forces both), then use `words.<key>` in `auth-form.tsx`.
2. **Add a new backend error code**: add it to `login.errors` in both languages in `i18n.ts`; `send` already maps `answer.error` to `words.errors[...]` with `words.fallback` as default.
3. **Add a new step (for example a new verification)**: add it to `type Step`, add a view branch in the JSX of `AuthForm`, choose the next step by passing a `codeStep` to `send`, and extend `submitCode`. Add its styles to `login.module.css`.
4. **Allow another return address**: edit `safeReturn` in `Ansekai/frontend/src/lib/return-to.ts` (shared with `components/motion/return-after-sign-in.tsx`). Keep the pattern strict.
5. **Add a new sign in provider**: add another plain `<a href="/api/auth/<provider>">` next to the Google link in the first step, and make the backend redirect back to `/login?error=...` or `?second=...` using the codes already handled.
