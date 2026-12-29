# frontend-app-admin — part 3: opening the admin side, the codes, and the page Plans

## What this part is

This part covers two things that belong together. First the **gate**: how a session opens the admin side with the password, the code of the authenticator app and a code by mail, and how a change that can do harm asks for all three again. Then the page **Plans**, the one with the most critical changes: the plans of this server, their limits and prices, and the price codes of Paddle.

The panel decides nothing about codes. Which change is **critical** is only known to the server (`backend/src/site/critical.cpp`, see [backend-site, part 2](../backend-site/part-2.md)). The panel sends every change as it is. When the server answers that it wants the codes, the panel asks for them and sends the same change again.

## How it works from start to finish

```
/<admin>/<tab> -> AdminPage (admin-page.tsx): GET /api/admin/state
   null                -> 404
   locked: true        -> UnlockScreen (unlock.tsx)
   secondStep: false   -> SecondStepGate (part 1)
   else                -> AdminPanel inside AdminCalls + PlansContext

useAdmin().post("/api/admin/<x>", body)
   -> sendChange (change.ts)
   404 and the state says locked      -> UnlockDialog over the page, then the same change again
   409 admin_email_required           -> EmailFirst, the answer is cancelled
   403 confirm_required { words }     -> ConfirmChange:
          password + six digits  -> POST /api/admin/confirm { path, body, password, second } -> { ticket, words, email, minutes }
          code of the mail       -> the change again with X-Ansekai-Confirm: <ticket>.<code>
   anything else                      -> the caller gets it
```

The caller waits for one answer, as if there had been no question. When the admin closes a question the answer has `cancelled: true`: nothing happened, and the component says nothing.

## Files

### admin-page.tsx — what every page shows

#### `AdminPage({ params, tab })`
Async server component, every `page.tsx` of the folder draws only this. It asks `adminState` with the cookies and the address of the visitor (`x-ansekai-client`, set by `server.mjs`) and picks what shows:

| Answer | What shows |
|---|---|
| nothing | `notFound()`, the usual 404. The proxy already sent strangers there, this is the second wall |
| `locked` | `UnlockScreen`. Nothing of the page is in the answer |
| `secondStep` is `false` | on `site` the `SecondStepGate`, every other tab redirects to it |
| else | `AdminPanel`. For the tab `network` it also loads `adminNetwork`, and gives a 404 when that is empty |

### admin-calls.tsx — every change of the admin side

#### `useAdmin()`
Gives the object every component of the folder talks to the server with, and throws outside of `AdminCalls`:

| Field | What it does |
|---|---|
| `path` | The hidden path, for links |
| `gate` | Does this server ask for the codes at all. The panel hides "Lock" without it |
| `get(path, signal)` | Reads one thing, `signal` calls it off |
| `poll(path)` | The same for a timer. It never waits for the unlock dialog and never opens it a second time |
| `post(path, body)` | Changes something, with all questions in between |
| `upload(path, file, options)` | The same for a file, `onProgress` hears how many bytes are on their way |

Each answers with an `AdminAnswer` and never throws.

#### `AdminCalls({ path, gate, language, children })`
Holds the one dialog of the page and the line of questions: two changes at once ask one after the other (`line`), and several requests that find the side locked share one unlock dialog (`opening`). Drawn by `AdminPanel` and by `SecondStepGate`.

- `throughLock(call, timer)`: a session whose eight hours ended gets 404 for everything. On a 404 it asks for the state, opens the unlock dialog when that says `locked`, and then sends the request again. What a timer reads (`timer`) gives up at once while the dialog stands there, else a page left open overnight would send thousands of requests the moment it is unlocked. When the admin closed the dialog a timer doesn't open it again, everything the admin does afterwards does.
- `send(change)`: 409 `admin_email_required` opens `EmailFirst`, 403 `confirm_required` opens `ConfirmChange` with the words of the answer. When the hours end while the codes for a change are typed, the side is opened again and the change asks anew.

### change.ts — one request, without questions

The only file of the admin side that makes requests. `lib/admin-calls.test.ts` looks through the panel that no other one does, that only the dialogs send without their questions, and that nothing outside of the admin side calls its routes (only `lib/site-fetch.ts` does, the pages ask for the state with it). `npm test` fails with the name of the file.

#### `type AdminAnswer`, `type Change`, `cancelledAnswer`
`AdminAnswer`: `ok`, `cancelled`, `status` (0 when nobody answered) and `body` (the parsed JSON, or null). `Change`: `path`, `body` (an object or a file), `type` and `onProgress` for a file.

#### `sendRead(adminPath, path, signal)`
GETs with `X-Ansekai-Admin`, never cached. A read that was called off is `cancelled`.

#### `sendChange(adminPath, change, confirm)`
POSTs the change with `X-Ansekai-Admin`, and with `X-Ansekai-Confirm` when `confirm` is given. A file with `onProgress` goes by `XMLHttpRequest`, because `fetch` doesn't tell how far an upload is.

#### `lockedState(adminPath)`
After a 404: asks `GET /api/admin/state` whether the side is locked. Gives the locked state, or null when the 404 means something else.

### confirm-change.tsx — the question before a critical change

#### `ConfirmChange({ adminPath, language, change, words, onDone })`
A `<dialog>` in two steps. On top of both stands the list `words`, what the change does. The server writes it, and the mail says the same. A long list scrolls by itself, so the fields and the buttons stay on the screen.

1. Password and the six digits of the app. `ask` posts them with the path and the body of the change to `/api/admin/confirm`. The body has to be exactly the one of the change: the ticket is for this request alone.
2. The code of the mail. `confirm` sends the change itself with ticket and code. Another mail can be asked for after a minute (`useMailWait`), it needs the next code of the app.

What the answers do:

| Answer | What happens |
|---|---|
| `wrong_password`, `wrong_code` | The dialog stays and says which one it was, that field has the focus |
| `too_many_tries`, `too_many_mails` | It says when to try again (`retryAfter`) |
| `code_expired`, `confirm_changed`, `confirm_required` | Starts over at step 1, the password is still there |
| `confirm_done` | The change was sent before and its answer got lost. The dialog says so (`ranBefore`) and offers to load the page again, which shows whether it was made, or to stay for what was typed and isn't saved |
| no answer | It says so, nothing is lost |
| anything else | The dialog closes and the caller gets it, its form knows the word |

To turn the second step off (`/api/admin/second-factor/disable`) the first step also takes a recovery code: whoever lost the phone has nothing else. While a request runs, Escape doesn't close the dialog.

### unlock.tsx — opening the admin side

#### `UnlockForm({ state, onOpen, onTyping, leave })` (private)
`state` is the `LockedState` of the server: `needs` says what is missing, `email` is the address with only its first letter. With `password` and `second` in `needs` it asks for both and posts them to `/api/admin/unlock`; the sixth digit sends them. Within ten minutes of a sign in with the second step `needs` has only `mail`, then a button sends the mail. When the ten minutes are over by the time it is pressed, the server wants the other two as well: the form asks for all three from there on (`first`) and says why. After it comes the code of the mail, `POST /api/admin/unlock/code { ticket, code }`. An admin without an email is in after the first step.

#### `UnlockScreen({ state })`
Stands in place of every page of the admin side, in the look of the sign in, with its `CodeBoxes` and `CodeWindow`. When it is open `router.refresh()` loads the page itself.

#### `UnlockDialog({ state, onDone })`
The same form over a page that was open for longer than the eight hours. What was typed on the page stays.

### gate-parts.tsx — what both have in common

`AppCodeInput` shows six digits as `000 000`, `MailCodeInput` letters and digits as `K7QM 4TXP`; both give the caller the plain code. `useMailWait(sentAt)` counts the 60 seconds until another mail, `waitText(seconds, language)` writes "in 5 minutes".

### `lib/app-code.ts` — a code of the app that was used

Each code of the app works once, and the next one is up to half a minute away. `spendCode` remembers the last one of this tab in `sessionStorage` for 90 seconds, also over a reload, `isSpent` says whether a typed one is that, and `secondsToNextCode` how long to wait. So typing it again is told at once and costs no try. The sign in, the two dialogs, the email card and the setup of the second step use it; `app-code.test.ts` tests it.

### email-first.tsx — an admin without an email

#### `EmailFirst({ adminPath, language, onDone })`
A dialog that says that critical changes are confirmed by mail, with a link to the Setup page.

### forms.tsx — small parts of the cards

`Mark` (a drawn tick or cross, never a letter: a screen reader would read its name), `Tag` (a state in a word, with `tone` good, wait or bad), `WaitingCard` (the card of an answer that isn't there yet or didn't come) and `Said` (what came of the last press, beside its button). Their classes are in `forms.module.css`, the setup cards and the page Plans share it.

### plans.tsx — the page Plans

#### `Plans({ words, title, text, language, onChanged })`
Loads `GET /api/admin/plans` and shows the plans by price, or the editor of one of them. Every change answers with the whole page again, `keep` takes it and calls `onChanged`, which refreshes the plans all other pages know. State: `known`, `failed`, `open` (`{ plan, fresh }`, the editor), `asking` (stop or delete), `pending`, `problem`, `said`.

- "New plan" and "Copy" open the editor with a copy, "Edit" with the plan itself. Both are closed once the server has as many plans as it takes (`most`, 8).
- "Stop selling" and "Delete" ask with a `ConfirmDialog`. Only a stopped plan has "Delete", and that one asks for the codes after it.
- `whyNot(answer, words, language)` writes why a plan can't go: who still has it (`plan_in_use` with counts and up to five names), or until when a checkout can still be open (`plan_sold_lately`).
- `readAgain()`: somebody else changed or deleted something meanwhile. The page reads the plans again and says so, a plan that is gone is named. A copy that is typed goes on.
- A note stands on top when the pages for search engines name a plan with a price it no longer has. Their text is fixed, `namedPlans` in `lib/pages/index.ts` says what they name.

#### `PlanRow(...)` (private)
One plan: name, price, tags (free, most popular, on sale or not, a code for production and for the sandbox), six numbers, who has it, and the buttons. The free plan has no tag of a sale and no button to stop it.

### plan-editor.tsx — one plan

#### `PlanEditor({ plan, fresh, known, words, language, onKept, onMade, onMoved, onCopy, onStop, onBack, said })`
Works on a `Draft`. `canCount` says whether price and limits can change: for a new plan, and for one nobody ever had (`used` is false). Otherwise these fields are closed and the page says to copy it.

- `make()`: a new plan goes to `POST /api/admin/plans/create` with everything, codes too. Its switch "On sale" is off until the admin turns it on.
- `keep()`: a plan that is there. Limits, price, times and the codes of each environment that changed go together in one `POST /api/admin/plans/save`, so the codes are asked once however much changed, and a new price and its code can move in one go. After it name, notes and the label go to `change`, that asks for no code. Closing the question leaves the whole plan as it was.
- `refuse(answer)`: puts the reason of the server at the field it is about (`fieldOfError`), at a code, or beside the button. On `plans_changed` and `plan_used` the plans are read again first.
- For a plan that is there the switches for sale and trial work at once (`turn`, stopping asks in a `ConfirmDialog` first): `sell` (critical), `stop` and `trial`.
- The bar at the end says before a save whether it will ask for the codes.
- Leaving with something typed asks first.

Every critical body carries `revision`, the state of all plans and prices the page has seen. When somebody else changed one of them meanwhile the server answers `409 plans_changed` and does nothing: `onMoved` reads the plans again, `moved` keeps what was typed and lets every other field follow, the page says so, and the next save asks anew.

### plan-codes.tsx — the price codes of Paddle

#### `useLooks(draft, plan, keys)` (private), `useJudgedCodes(...)`
Half a second after the last key each new code is asked with `GET /api/admin/plans/price?environment&interval&id`, each one once. Three requests of the server wait for Paddle at once, one more gets 503 `paddle_busy`: the code is asked again a moment later (`busyPause`, `busyTries`). A price without `cents` is one the server hasn't asked Paddle about yet, like after the codes of an env file were taken over, so it is asked like a new one. `useJudgedCodes` writes below every code what Paddle sells there, or why it can't be this one: archived, another interval, not in dollars, a twin with a trial or another price. In production the month has to cost what the plan says; in the sandbox a difference is only told. While the price of the plan can change, a button takes over the amount of Paddle. The server checks every new code again. A month or a year whose codes are the saved ones (`codesOf`) stays as it is, the server doesn't look at it: what is odd about it is told and holds nothing else back.

#### `PlanCodes(...)`
Four fields for each environment: month, month without a trial, year, year without a trial. The switch for the free trial stands below them.

### plan-draft.ts — a plan while it is typed

Every number is a text in the unit a person thinks in.

- `draftOf(plan)`, `copyOf(plan)`: the draft of a plan, and of a copy: with its limits, without name, id, notes, price and codes, and not on sale.
- `moved(draft, before, now)`: what was typed, on a plan that changed meanwhile.
- `idOf(name)`: the short name a name suggests.
- `limitsOf`, `budgetsOf`, `centsOfDraft`, `pricesOf`: back into what the server takes. Null is no limit.
- `wrongIn(...)`: what is wrong, a line for each field, also a name another plan has. `ranges` has the same limits as `check_limits` in `backend/src/auth/plans.cpp`; the server has the last word.
- `changesIn(draft, kept)`: which parts changed: words, numbers, codes of an environment.

### plan-cards.tsx — the words on the cards of the landing

#### `PlanCards({ pricing, plans, language, words, onChange })`
Part of the landing editor, in the section with the prices. Name and price of a card always come from the plan. For each plan on sale the admin can write a note, the button and the perks in other words; an empty field shows as a placeholder what the plan gives by itself. The words are found by the name of the plan. Those of a name no plan has are listed at the end and can be taken away. How a card is put together is in [`lib/plan-cards.ts`](../frontend-lib/part-2.md#frontendsrclibplan-cardsts--the-cards-of-the-landing).

### plans-context.tsx and plan-choice.tsx

`PlansContext` holds every living plan, also those nobody can buy any more: accounts, gifts and requests still name them. `usePlans()` reads it, `useGivable()` gives the paid ones, the cheapest first. `PlanChoice` is the field for the plan of a gift: pills for up to three plans, a list for more.

### CSS modules

- `gate.module.css`: the dialogs of the gate.
- `forms.module.css`: cards, rows, fields, tags and buttons of the setup page and the page Plans.
- `plans.module.css`: the list and the numbers of the page Plans.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| The admin side stays open | 8 hours | set by the server, `kAdminHours` |
| A code by mail | 10 minutes | the server says it as `minutes` |
| `waitForMail` | 60 s | until another mail can be asked for |
| `pause` (plan-codes) | 500 ms | without a key before Paddle is asked |
| `busyPause`, `busyTries` (plan-codes) | 1.5 s, 8 | until a code is asked again while Paddle is busy, and how often |
| `life` (app-code) | 90 s | how long a used code of the app is remembered |
| `mostPills` | 3 | more plans than this are a list |
| Plans | 8 at most | the server says it as `most` |
| Name, short name, note | 2 to 24, 2 to 24, 80 | `wrongIn` and the server |

## Things that bite

- The body for `/api/admin/confirm` and the one of the change have to be the same. Build it once, before the question, and never put a time or a random number into it.
- Say nothing when an answer is `cancelled`, and leave what was typed.
- The plans every page shows come from the server page (`state.plans`). A new list in a state of a component would be old on the other pages.
- Renaming a plan leaves the words of the admin on its landing card behind, they are found by name.
- `ranges` in `plan-draft.ts` and the ones of the server have to be the same, else the admin types the codes for a number that is refused.

## How to change it

1. **Make a change critical, or no longer.** Only in `kTable` of `backend/src/site/critical.cpp`, with its words. The panel follows by itself.
2. **Add a limit to a plan.** The server first (see [backend-auth, part 1](../backend-auth/part-1.md)). Then `PlanLimits` and a line in `perksOf` in `lib/plans.ts`, a range in `plan-draft.ts`, a field in `plan-editor.tsx` and its name in `planWords.fields`, in both languages.
3. **Add a word for a refusal.** `planWords.errors` in `lib/i18n.ts`, and `fieldOfError` when it is about one field.
