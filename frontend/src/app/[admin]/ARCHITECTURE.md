# ARCHITECTURE: the admin area (`frontend/src/app/[admin]`)

Detailed per-function notes: [part 1](../../../../guide/en/frontend-app-admin/part-1.md), [part 2](../../../../guide/en/frontend-app-admin/part-2.md), [part 3 (the codes and the page Plans)](../../../../guide/en/frontend-app-admin/part-3.md), index: [README](../../../../guide/en/frontend-app-admin/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## 1. What it is

The hidden admin area of the Ansekai website (Ansekai = the game backend). It is a Next.js folder where `[admin]` is a dynamic segment holding the secret admin path. It has no server logic of its own: it draws screens and calls `/api/admin/...` on the C++ backend. **main** = the server that owns accounts and settings, **node** = extra server running rooms.

## 2. Parts and how they talk

```
proxy.ts (middleware) ---> [admin]/<tab>/page.tsx (server component)
                                   |  props: state (AdminState), tab, network (network tab only)
                                   v
                             AdminPanel  (admin-panel.tsx, client)
      +----------+-----------+--------+---------+----------+----------+
      |          |           |        |         |          |          |
   setup cards  Network     Users   Observe   AdminMetrics  part-2 tabs  StoresBehind
 (alerts,email, +AdminServers, OfficeCard                    (docs, incidents, operations
  legal,payments, +AdminRollout                               +Revenue, plan-requests, plans,
  security)                                                   pre-registrations, Jams, Mail, GamePicker)
   landing tab: AdminHero (video-file.ts) + section editor + PlanCards
      \___ reads: useAdmin().get   changes: useAdmin().post | upload   -> change.ts -> /api/admin/... ___/
```

Every `page.tsx` is only its metadata and `<AdminPage tab="..."/>` (`admin-page.tsx`, server component): it asks for the state and picks what shows, a missing page, `UnlockScreen`, `SecondStepGate` or `AdminPanel`.

The parent passes down `words` (translations), `language` and small callbacks (`onSaved`, `onChange`). Siblings do not talk to each other. Two things are shared: `AdminCalls` (`admin-calls.tsx`) with the hidden path and every request, read with `useAdmin()`, and `PlansContext` (`plans-context.tsx`) with every living plan, read with `usePlans()` and `useGivable()`. The plans always come from the prop `state.plans`, never from a state, and the page Plans calls `router.refresh()` after a change: Next keeps hidden pages alive, they would go on with an old list.

## 3. Main data flows

First load:
```
GET /<adminPath>/users
 -> proxy.ts: adminState(path, cookie, client)  (null -> rewrite to 404)
 -> AdminPage: adminState again (null -> notFound(), locked -> UnlockScreen)
 -> <AdminPanel state tab="users"/>   (state is the first copy of the settings)
 -> Users: useEffect -> useAdmin().get("/api/admin/users?...") (200 ms debounce) -> list
```
Change something:
```
button -> useAdmin().post("/api/admin/<x>", body) -> { ok, cancelled, status, body }
       -> component replaces its copy  (or bumps `version` to reload)
```
A critical change, what is critical is only known to the server (`backend/src/site/critical.cpp`):
```
post -> 403 confirm_required { words }  -> ConfirmChange (confirm-change.tsx): password + six digits of the app
     -> POST /api/admin/confirm { path, body, password, second } -> { ticket, words, email, minutes }, a mail is on its way
     -> code of the mail -> the same request again with X-Ansekai-Confirm: <ticket>.<code>
     -> the caller gets that answer as if there had been no question; closed -> { cancelled: true } and nothing is told
```
Wrong codes stay in the dialog and say which one it was. A ticket that ran out, or something that changed meanwhile, starts over with the password still there. A change that was sent before and whose answer got lost (409 `confirm_done`) isn't asked again: the dialog offers to load the page anew, which shows whether it was made, or to stay for what isn't saved yet. Another mail after a minute needs the next code of the app, each one works once: the last one that was used is remembered in this tab (`src/lib/app-code.ts`), so typing it again is told with the seconds until the next one and costs no try. Two changes at once ask one after the other.

Entering (`unlock.tsx`): a locked session gets `{ locked, needs, email, language }` and nothing else. `POST unlock { password, second }`, then `unlock/code { ticket, code }`. Right after a sign in with the second step `needs` has only the mail; when that is too long ago by the time the mail is asked for, the form asks for all three. When a page was open for longer than the session may use the admin side, any request hears 404, asks for the state, shows the same form over the page and is sent again once it is open: what was typed is still there. A page that reads by itself doesn't ask a second time after the form was closed, a change does. "Lock" in the menu ends it at once and loads the page anew; it is missing on a server without the gate (`state.gate` false).

Plans (`plans.tsx` list, `plan-editor.tsx`, `plan-codes.tsx`, `plan-draft.ts`):
```
GET /api/admin/plans -> list -> copy or edit -> Draft: every number as text in its unit (plan-draft.ts)
code typed -> half a second later GET plans/price -> what Paddle sells there, or why it can't be this one
save, new  -> create (one confirmation)
save, old  -> save (limits, price, times and codes together, one confirmation) -> change (words, no codes)
switches   -> sell | stop | trial at once, a new plan is saved with its switch
```
Every answer is the whole of `GET /api/admin/plans`. Its `revision` goes along with every critical change: when the plans moved since, the server answers 409 `plans_changed`, the page reads them again and keeps what was typed (`moved` in `plan-draft.ts`), and the next save asks anew. A code the server couldn't ask about because Paddle was busy is asked again by itself. The limits and the price of a plan somebody had are closed, in a copy they are open. New codes are checked before the dialog opens and again by the server, saved ones hold nothing back.

A new video behind the headline (`admin-hero.tsx`, `video-file.ts`):
```
file -> readVideo: does this browser play it, size, length, first frame -> picture (WebP), sky color, light or dark words
     -> preview on a computer and a phone, all still in the browser
"add to the list" -> useAdmin().upload per file -> POST /api/admin/hero/upload?kind=picture|video -> id
                  -> the scene stands in the list, nobody else sees it
"save"            -> POST /api/admin/hero {order, scenes} -> the landing shows it, files no scene has any more are deleted
```
Polling: `Network`/`AdminRollout` every 3 s, `Observe` 5 s, `useDatabases` (which databases every server reaches) and `ServerUseCard` (`admin-use.tsx`, what accounts use on the servers) 15 s, `OfficeCard` (`admin-office.tsx`, what a main looks up after a restore and what the admin decides there) 10 s, `AdminMetrics` 60 s, each with an `active` flag or `AbortController`. `AdminMail` asks every 2 s, but only while a check runs, and goes on after an answer that got lost.

Addresses of ours for the mails of games (`admin-mail.tsx`):
```
GET /api/admin/mail -> not configured: how to set it up (deploy/ses.sh)
"Check now"  -> POST check  -> asks every 2 s until a bounce and a complaint came back
the switch   -> POST switch -> refused with check_first until a check went well
a question, a number, a stop, a name, a mailbox -> POST decide | limit | stop | name | mailbox -> the whole page again
```

Secrets: Telegram token, Discord webhook, payment keys and the password of ScyllaDB go up only. The server answers without them. A join code comes down once, in the answer that made it.

## 4. State and where it lives

- Memory (React `useState`): every list, form draft, open dialog. It is lost on reload.
- Database and files: none in this module. The truth is in the backend (site settings, accounts, docs, incidents...).
- Browser storage: only the code of the app that was used last, in `sessionStorage` of the tab for 90 seconds. It is worth nothing any more by then.
- The words of the admin on the cards of the plans: `content.<language>.pricing.plans`, found by the name of the plan, an empty field follows the plan (`editableWords` in `@/lib/plan-cards`).
- `AdminPanel` keeps `settings.language` (admin UI language) and `editing` (landing text language) separate.
- Landing save stores only the difference from `defaultContent` (`changedFrom`). The scenes behind the headline are saved apart from it, as a whole list.

## 5. Threads and locks

Browser JavaScript is single-threaded; there are no locks. The real risk is a late answer arriving after the component is gone or after a newer request. Pollers use an `active` flag or `AbortController`. Several loaders start in `window.setTimeout(..., 0)` to avoid setting state synchronously in an effect.

## 6. Failure and recovery

- The requests of `useAdmin()` never throw: nobody answered is status 0. A failure becomes a message with `role="alert"`, a closed question becomes none.
- A card of the setup page that waits or failed says so with `WaitingCard`, it never just stays away.
- Optimistic updates (`pickTransport`, `openRequests`) roll back; server-answer updates (`move`, `save`) change nothing on failure.
- `Revenue` returns `null` on failure, so the card vanishes silently.
- Paged lists (`PlanRequests`, `PreRegistrations`) reload pages 0..current after each change. `AdminMail` goes back to the first page, the answer of a change has it.
- Fallback texts for some errors are hard-coded English.

## 7. Security boundaries

- Layer 1: `src/proxy.ts` checks `adminState` for the paths `/<admin>` and `/<admin>/<known tab>`; failure shows the usual 404 (a guess looks like a typo).
- Layer 2: `AdminPage` calls `adminState` again and `notFound()` on null. A locked session only gets `UnlockScreen`, nothing of a page is in its answer.
- The panel decides nothing about codes: it shows the dialog when the server asks for one. At its start the server compares its list of critical routes with all routes of the admin side.
- Second step: when `state.secondStep === false`, `AdminPage` redirects every tab to `/<admin>` and draws there `SecondStepGate` (`second-step-gate.tsx`) instead of the panel: a card with the texts `secondRequired` and `secondRequiredText`, `AdminSecurity` (its `onEnabled` prop tells the gate that the step is on) and then a button (`secondContinue`) that reloads the page. Nothing else of the admin side opens until then; the server refuses the routes anyway.
- Layer 3: the backend checks the header `X-Ansekai-Admin` plus the signed-in admin session on each `/api/admin/*` route (`kAdminHeader`, `ansekai::site::admin_of` in `backend/src/site/site.cpp`). The frontend is never trusted alone. `admin_of` also wants a session that opened the admin side with the password, the app and the mail; a locked one gets 404 from every route but the state, `unlock`, `unlock/code` and `lock`. An admin without a second step gets nothing from it either; only `/api/admin/state` (answers `secondStep: false`) and the second-factor routes still work for it.
- What `readVideo` checks is for the admin's comfort. The server looks at the size and the first bytes of every file and at every field of a scene itself.
- `page.tsx` sets `robots: { index: false, follow: false }`.
- `dangerouslySetInnerHTML` is used for the docs markdown preview; safety depends on `renderMarkdown` (outside this module).
- Opening, confirming, the second step and the test of the alerts count as sign ins in the rate limit of the backend (`kAuthPaths` in `site.cpp`), one address gets few of them in a minute.
- Destructive buttons often have no confirm (incidents, listings, servers, rejects). `cancelPlan` uses `window.confirm`; network actions, docs delete, and in `AdminMail` turning the addresses off, stopping a developer and taking a name away use `ConfirmDialog`. Switching new games off on a server says first where they go then (`stopPoints`), its button isn't red because it can be turned on again. What the server holds for critical asks for the codes after that.
- The key for Amazon never comes to this page, only the region and the domain. What needs rights in the AWS account, like lifting a stop of Amazon, is a command to copy and not a button.

## 8. Performance limits

- Small data; costs come from polling (3 s, 5 s, 60 s) and from the reload-all-pages pattern in paged lists.
- Users search is debounced 200 ms.
- Nothing is cached: reads use `cache: "no-store"`.
- A video has 16 MB at most, its picture is made in the browser and is under 1.9 MB. Files are sent one after the other.

## 9. How it is tested

There are no test files inside this folder. `src/lib/admin-calls.test.ts` (`npm test`) fails when a file here sends a request past `change.ts`, or when a file outside names a route of the admin (only `src/lib/site-fetch.ts` may, the pages ask for the state with it). The backend end-to-end tests that call `/api/admin/...` are in `backend/tests/e2e/`: `website.py` (`test_hero` covers the scenes), `alerts.py`, `operations.py`, `network.py`, `metrics.py`, `billing.py`, `plans.py` (the page Plans), `admin_gate.py` (opening the side and the codes, every critical route), `security.py`, `oauth.py`, `faults.py`, `native.py`, `jams.py`, `ready_mail.py` (the page Mail), and `harness.py` (helper). (unclear: which assertions cover which tab.) The frontend code is checked by TypeScript and ESLint (`frontend/eslint.config.mjs`) (unclear: not run here).

## 10. How to add or change

1. New tab: add to `type Tab`, the `SideMenu` groups and the map of titles in `admin-panel.tsx`; add `words.<tab>` and `words.<tab>Text` (en and tr) in `@/lib/i18n`; render `{tab === "<tab>" && ...}`; copy a `page.tsx` into `[admin]/<tab>/`; **also add the tab name to `adminPages` in `src/proxy.ts`**, or the proxy will not guard it; add the backend route.
2. New setup card: copy `AdminAlerts` (`get` on mount, `WaitingCard` until loaded), take the classes of `forms.module.css` and the parts of `forms.tsx` (`Tag`, `Said`), add texts, place it in the setup block. The page Plans has the same classes.
3. New alert channel: field in `type Alerts`, state, input, `save` body, error code in the `errors` map, `names` map in `test()`.
4. New graph: key in server metric points, `chart(...)` call in `admin-metrics.tsx`, formatter from `@/lib/metrics`.
5. New user-menu item: `onX` prop in `AccountActions`, `role="menuitem"` button, async function in `Users` posting to `/api/admin/users/<x>` and bumping `version`.
6. New incident or store kind: extend the type and list (`incidents.tsx` or `operations.tsx`), add words and CSS `data-kind`, and update the server checker.
7. New setting of a scene of the landing: `SavedScene` and `sceneOf` in `src/lib/hero.ts`, `Settings` and `insert` in `admin-hero.tsx`, `hero::read` in `backend/src/site/hero.cpp`.
8. New limit of a plan: `PlanLimits` and a line in `perksOf` in `@/lib/plans`, a range in `plan-draft.ts`, a field in `plan-editor.tsx`, its name in `planWords.fields`, and the server.
9. Ask and change things only with `useAdmin()`: a `fetch` of its own can't open a locked side and can't ask for the codes, `npm test` finds it. Tell nothing when `cancelled`. Add both languages, and copy the unmount guard for any poller.
