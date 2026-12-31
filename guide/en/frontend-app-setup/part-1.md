# frontend-app-setup — part 1: the setup page (page.tsx, setup-form.tsx)

## What this part is

Ansekai is a game backend you run on your own machines. Tsunagi is its io_uring network engine, but this part has nothing to do with it. This part is the first screen a person sees on a brand new server: the **setup wizard**, a page at `/setup` built with Next.js (React, App Router) in `Ansekai/frontend/src/app/setup`.

A server can have one of two roles. A **main** is the server with the website, the admin panel and the database of accounts. A **node** is an extra server that only runs games and joins a main's network. The wizard asks one question at a time and, at the end, sends the answers to the backend route `POST /api/setup`. It sends nothing before the last step. A main asks for an admin account and how public the site is. A node asks only for a join code and its own name. A "region" (a free text like "Europe", the place where this server lives) is asked in both cases, and so is the **setup code** that `install.sh` printed, when the server has one.

The folder has three files: `page.tsx` (the page shell), `setup-form.tsx` (all the logic and screens) and `setup.module.css` (styles). Texts come from `dictionaries[language].setup` in `@/lib/i18n`, so the wizard can change language while you use it.

## How it works from start to finish

```
browser opens /setup
   |
   v
proxy.ts: server not set up AND request from this machine?  -> let through
          not local -> 404 ; already set up -> redirect to /
   |
   v
SetupPage (server component) -> Logo + <Setup/> (reads the site) -> <SetupForm needsToken/> (client component)
   |
   v
main : welcome > language > role(+code) > games(+region) > admin > access > [verify] > done
node : welcome > language > role(+code) > games(+region) > node > done
   |                                         |
   | finish(): POST /api/setup {admin...}    | join(): POST /api/setup {role:"node",...}
   | verify(): POST /api/account/email/code  |
   | resend(): POST /api/account/email       |
```

1. The proxy (`frontend/src/proxy.ts`) decides who may see `/setup`. While the server is not set up, only this machine ("local") can; every other path on this machine redirects to `/setup`, and any outside request gets a 404. (On a server already set up as a node, every page is a 404, so `/setup` is not reachable there either.) After setup, `/setup` redirects to `/`.
2. `SetupPage` draws the logo and the form.
3. The user steps through screens. `go(next)` clears the error and changes the step.
4. On a main, `checkAdmin` checks that both passwords match, `finish` posts everything. If the backend returns a verification ticket for the email, the wizard shows the `verify` step; otherwise it goes straight to `done`.
5. On a node, `join` posts the join code and the name. The backend answers with the list of network members, shown on `done`.
6. On `done` for a main, the screen shows the secret admin address (`origin/adminPath`) with a copy button and two links.

The backend route is registered in `backend/src/site/site.cpp` (`router.add("POST", "/api/setup", ... setup(config, request) ...)`). This guide does not cover the backend side. The backend decides which error codes exist; this form only reacts to the ones it knows (see below).

## Files

### `Ansekai/frontend/src/app/setup/page.tsx` — the page shell of `/setup`

A tiny server component. It reuses the CSS module of the login page (`../login/login.module.css`, imported as `styles`) for the page, header and main areas, so setup looks like login. It has no state; `Setup` asks the backend about the site.

#### `metadata` (exported constant)
Next.js metadata object. Sets the browser tab title to `Setup · Ansekai`. Used automatically by Next.js. `robots.ts` also lists `/setup` as disallowed for crawlers.

#### `SetupPage()` (default export)
Returns a `div.page` with a `header` holding `<Logo href="/setup" />` (the logo links back to the wizard itself, not to `/`, since `/` is not reachable before setup) and a `main` holding `<Setup />` inside `Suspense`, so the shell shows first. No parameters. Called by Next.js when `/setup` is requested. The comment says the proxy only lets this machine in while the server is not set up; this file does no check itself.

#### `Setup()` (async, private)
Reads `getSite()` and draws `<SetupForm needsToken={site.setupToken === true} />`: does this server ask for a setup code.

### `Ansekai/frontend/src/app/setup/setup-form.tsx` — the whole wizard (client component)

Starts with `"use client"` because it uses state, `fetch` and the clipboard. Imports: `Image` and `Link` from Next, `useState` and `FormEvent` from React, the `Arrow` icon and `SwitchRow` toggle from `@/components/ui`, and `dictionaries`, `languages`, `Language` from `@/lib/i18n`. Two CSS modules: `login` (shared with the login page) and `styles` (`setup.module.css`).

#### `type Access = "local" | "public"`
How reachable the site is. `"local"` means only this machine, `"public"` means the internet. Sent to the backend as the boolean `public: access === "public"`.

#### `type Role = "main" | "node"`
The two server roles described above.

#### `flows` (constant)
An object that lists the steps for each role, in order. Main: `welcome, language, role, games, admin, access, verify, done`. Node: `welcome, language, role, games, node, done`. Declared `as const` so TypeScript knows the exact names. Used to compute `Step`, the progress bar and which step is current. Note: `verify` is in the main flow even though the wizard may skip it.

#### `type Step`
The union of all step names across `flows[Role]`. It is the type of the `step` state.

#### `welcome` (constant, string `"Welcome"`)
The big greeting on the first screen. It is not translated on purpose (the language is not chosen yet). It is split into letters to animate them one by one.

#### `SetupForm({ needsToken })` (exported component)
The only component. `needsToken`: the server has a setup code, the `role` step asks for it. Used by `page.tsx`.

**State** (all `useState`):
- `step` (starts `"welcome"`), `language` (`"en"`), `role` (`"main"`).
- Node data: `joinCode` (the code the admin of the main made for this server, looks like `ansekai-join:...`; it says where the main is), `name` (this node's name, placeholder `eu-1.example.com`), `members` (the list the backend returns after joining).
- Shared: `region`, `takesGames` (whether new games open on this server, yes at first), `token` (the setup code, trimmed when it is sent). `gamesAnyway` turns true when the main took a node but not its no.
- Admin data: `username`, `password`, `again` (password repeat), `email`.
- Verify data: `ticket` (the proof the backend gives so it knows which email code we mean), `code`.
- Access data: `access` (`"local"`), `landing` (false: whether the public landing page is on), `landingTouched` (false: has the user changed the landing switch by hand), `unlimited` (false: the "unlimited" switch; sent as `unlimited` and saved by the backend in `site_settings.unlimited`; the backend comment says that when it is left out, plans work as usual, so the switch lifts the plan limits (unclear: exact effect is on the backend side)).
- UI: `pending` (a request is running), `error` (message or null), `adminPath` (the secret admin path from the backend), `copied` (the copy button was pressed).

**Derived values**: `words` = `dictionaries[language].setup` (all texts); `flow` = the step list of the current role; `position` = index of the current step in it; `questions` = `flow.length - 2` (everything except welcome and done, so the progress bar counts the question steps, verify included for main).

Side effects: only through the inner functions below. There are no effects (`useEffect`) in this file.

#### `go(next)`
Clears the error and sets the step. Every back/next button calls it. Because the step container has `key={step}`, React remounts it on every change, which replays the CSS step animation.

#### `chooseAccess(next)`
Sets `access`. If the user has never touched the landing switch (`landingTouched` false), the landing switch follows: on for `public`, off for `local`. Once the user flips the landing switch, it stops following. Example: pick Public, landing turns on; flip landing off; pick Local then Public again, landing stays off.

#### `checkAdmin(event)`
Submit handler of the admin form. Calls `preventDefault`. If `password !== again` it sets `words.mismatch` and stops. Otherwise `go("access")`. Browser rules on the inputs (see below) run before this because the form is native. Nothing is sent to the server here.

#### `finish(event)` (async)
Submit handler of the access form; the real "create the main" call.
1. Sets `pending`, clears the error.
2. `POST /api/setup` with JSON `{ token, username, password, email, language, public, landing, unlimited, region, takesGames }`.
3. Reads the JSON body; a parse failure becomes `null` (`.catch(() => null)`).
4. Success means `response.ok` and `body.user.adminPath` exists. Then it stores `adminPath`. If `body.code.ticket` exists, the backend sent an email code: save the ticket and go to `verify`. If not (the code could not be sent), go to `done`; the comment says the email is left for the admin side to handle.
5. Failure: errors `invalid_username`, `username_taken`, `invalid_password`, `invalid_email` send the user back to the `admin` step; `invalid_region` sends them to the `games` step and `wrong_setup_token` to the `role` step, where these are typed. It uses `setStep` directly here so the error is not cleared. The message is `words.errors[body.error]` or the generic `words.failed`.
6. A network exception shows `words.failed`. `pending` is reset at the end.

Edge: a response that is ok but has no `adminPath` is treated as failure with `words.failed` (or the error text if one is present).

#### `verify(event)` (async)
Submit handler of the verify form. The admin is already created and signed in by this point; the code only proves the email belongs to them. Sends `POST /api/account/email/code` with `{ ticket, code }`, the code as it was typed (the server takes small letters, spaces and a dash too). On `response.ok` goes to `done`; otherwise shows the mapped error or `words.failed`.

#### `resend()` (async)
Called by the "resend" button. `POST /api/account/email` with `{ email, password }`. On success with a new ticket, replaces `ticket` and clears `code`. Otherwise shows an error. It sends the password again, so the backend can re-check the account (the reason is not stated in this file).

#### `join(event)` (async)
Submit handler of the node form. `POST /api/setup` with `{ token, role: "node", code: joinCode.trim(), name, language, region, takesGames }`. The code is trimmed to remove pasted spaces. Success needs `response.ok` and `body.members`; then it stores `members`, notes in `gamesAnyway` whether the main opens new games here although the answer was no, and goes to `done`. Otherwise it shows the mapped error or `words.failed`; `wrong_setup_token` also goes back to the `role` step and `invalid_region` to `games`.

#### `address` (derived constant)
If `adminPath` is set: `window.location.origin + "/" + adminPath` (empty origin during server render, guarded by `typeof window`). Otherwise an empty string. This is the hidden admin URL shown on the final screen.

#### Rendering, screen by screen
Layout: a wrapper (classes `login.wrap` and `styles.wrap`) with a dragon picture (`/characters/dragon.webp`, 720x900, class `login.guide`, alt text from `pictureAlt` in the chosen language, `priority`), then a card. The progress bar (an `ol` with one `li` per question, those up to `position` get the `reached` class, `aria-label` like "2 / 5"; a main has 5 question steps, a node has 3) is shown on every step except welcome and done. The step container carries `key={step}`.

- **welcome**: the word "Welcome" as letters in `span`s with an `animationDelay` of 70 ms times the index, a hardcoded line `Ansekai · Hoş geldin` (Turkish for "welcome"), and a round arrow button that goes to `language`.
- **language**: a radiogroup of buttons from `languages` (flag text = upper-cased id, label). Click sets `language`, and the whole wizard re-renders in that language. Back goes to welcome, Next to role.
- **role**: a form. Two radio buttons for main/node, each with a title and a small text. With `needsToken` a required input for the setup code (monospace, no autocomplete, with a hint that says where it is). Submit goes to `games`. Shows the error area. The error `p` has `key={error}` so it re-animates when the message changes.
- **games**: a form. Two radio buttons for whether new games open on this server, the no with a sentence that differs for a main and a node, and a required text input for `region` (max 40 chars, placeholder "Europe", with a hint). Submit goes to `admin` for a main and `node` for a node.
- **node**: form for joining. Fields: join code (monospace, autofocus, required), node name (required, with hint). Submit runs `join`. The buttons are disabled while `pending`; the label changes to `words.joining`.
- **admin**: form for the first admin. Username: 3 to 32 chars, pattern `[A-Za-z0-9_.\-]+`, autofocus. Email: type email, max 254. Password and again: 8 to 128 chars each, `autoComplete="new-password"`. Submit runs `checkAdmin`.
- **access**: form with two radio choices (local / public), a `SwitchRow` for the landing page (flipping it sets `landingTouched`), and a `SwitchRow` for unlimited. Submit runs `finish`. Back is disabled while pending.
- **verify**: shows `words.verifyText` with `{email}` replaced by the typed email. Code input for the eight letters and digits of the mail: `autoComplete="one-time-code"`, autofocus, required. Three buttons: resend, later (skip to `done`), verify.
- **done, node**: title, text, a "members" label and a list of the members' names in `code` with the role text (main or node).
- **done, main**: title, text, the address in `code` with a Copy button. It calls `navigator.clipboard.writeText(address)` and sets `copied` to switch the label. Two links: `/dashboard` (quiet) and `/{adminPath}` (the admin home).

Who calls what: `SetupForm` is used only by `page.tsx`. `/setup` is mentioned in `proxy.ts` and `robots.ts`.

### `Ansekai/frontend/src/app/setup/setup.module.css` — styles of the wizard
Not part of this chunk's code listing, but it exists. In one line each, the classes used: `wrap` and `card` (outer layout and the card), `step` (the step entry animation), `form` (form layout), `progress` and `reached` (progress dots), `welcome`, `hello`, `later`, `start` (first screen and its animated letters and button), `text` (paragraph), `choices` and `flag` (radio-like option buttons), `nav` (button row), `hint` (small help text), `mono` (monospace input), `members` (node list), `address` (admin address box), `quiet` (low-key buttons and links).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `flows.main` | welcome, language, role, games, admin, access, verify, done | Steps of a main. |
| `flows.node` | welcome, language, role, games, node, done | Steps of a node. |
| `welcome` | "Welcome" | Animated greeting, not translated. |
| letter delay | index * 70 ms | Stagger of the greeting animation. |
| `questions` | flow length - 2 | Count of progress dots. |
| initial language | `en` | Starting language of the wizard. |
| initial role | `main` | Preselected role. |
| initial access | `local` | Preselected access. |
| region max length | 40 | Input limit on the region. |
| username | 3 to 32, `[A-Za-z0-9_.\-]` | Browser-side check; the server checks again. |
| email max | 254 | Input limit. |
| password | 8 to 128 | Input limit on both password fields. |
| code | eight letters and digits | Email code input. |
| endpoints | `POST /api/setup`, `POST /api/account/email/code`, `POST /api/account/email` | The backend calls made. |
| error codes handled | `invalid_username`, `username_taken`, `invalid_password`, `invalid_email`, `invalid_region`, `wrong_setup_token` | Move the user back to a step; others use `words.errors[code]` or `words.failed`. |

## Things that bite

- **Nothing reaches the server until the end.** Going back and forth is free; the first request is `finish` or `join`.
- **The region is typed on the `games` step and the setup code on the `role` step, but both are sent in the final call.** That is why `finish` and `join` send the user back there after `invalid_region` or `wrong_setup_token`, not to `admin`. If you move one of the fields, update that branch.
- **The main flow always contains `verify`.** If you add or remove a step, `questions` (length minus 2) and the progress bar change; `done` and `welcome` must stay first and last because of that formula.
- **Error text lookup is by code.** `words.errors[body.error]` falls back to `words.failed`. A new backend error code needs a line in every language of `dictionaries` in `@/lib/i18n` (not read in this chunk) or users see the generic message.
- **Landing follows access only until touched.** `landingTouched` is never reset.
- **Password is kept in memory and re-sent** by `resend`. It stays in state after setup.
- **The first screen has hardcoded text** (`Welcome`, `Hoş geldin`); it will not follow the language.
- **Guard is outside this folder.** Security of "only this machine, only before setup" lives in `proxy.ts` and the backend, not here. The page itself would render for anyone who reaches it.
- **`navigator.clipboard`** needs a secure context (HTTPS or localhost). Its failure is not caught, so `copied` simply never turns true. (The call is `void`-ed, so a rejection would be an unhandled promise.)
- **Sign-in after setup.** The comment in `verify` says the admin is already signed in after setup; that happens in the backend response (cookie), not in this file (unclear: not visible here).

## How to change it

1. **Add a step to the main flow** (e.g. "plan"): add its name in `flows.main` at the right place; add a `{step === "plan" && (<form>...)}` block in `SetupForm`; wire the previous step's `go(...)` and the new step's back button; add the texts in `dictionaries[*].setup`; add the new field to state and to the `finish` body (and handle it in the backend `setup` in `backend/src/site/site.cpp`).
2. **Add a new server error code**: add a text under `errors` in every language's `setup` dictionary. If the error belongs to a field on an earlier step, add it to the `setStep("admin")` or `setStep("role")` conditions in `finish`.
3. **Add a new language**: add it to `languages` and `dictionaries` in `@/lib/i18n`; the language step lists it automatically.
4. **Add a new toggle on the access step**: add a `useState`, a `SwitchRow` next to `unlimited`, and put the value in the `finish` JSON body.
5. **Change the node join request**: edit the `join` body and the `members` type; the backend must return `members` or the success check fails.
