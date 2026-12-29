# ARCHITECTURE: the admin area (`frontend/src/app/[admin]`)

Detailed per-function notes: [part 1](../../../../guide/en/frontend-app-admin/part-1.md), [part 2](../../../../guide/en/frontend-app-admin/part-2.md), index: [README](../../../../guide/en/frontend-app-admin/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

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
 (alerts,email, +AdminServers                                (docs, incidents, operations
  legal,payments +AdminRollout                                +Revenue, plan-requests,
  +prices,security)                                           pre-registrations, Jams, Mail, GamePicker)
   landing tab: AdminHero (video-file.ts) + section editor
      \___________ each fetch("/api/admin/...", header X-Ansekai-Admin) ____________/
```

The parent passes down only `adminPath`, `words` (translations), `language` and small callbacks (`onSaved`, `onChange`). Siblings do not talk to each other. The one shared thing is `AdminPathContext` (in `game-picker.tsx`), so the landing editor can give the admin path to `GamePicker`.

## 3. Main data flows

First load:
```
GET /<adminPath>/users
 -> proxy.ts: adminState(path, cookie, client)  (null -> rewrite to 404)
 -> page.tsx: adminState again (null -> notFound())
 -> <AdminPanel state tab="users"/>   (state is the first copy of the settings)
 -> Users: useEffect -> GET /api/admin/users?... (200 ms debounce) -> list
```
Change something:
```
button -> POST /api/admin/<x> (JSON) -> server answers new state/list
       -> component replaces its copy  (or bumps `version` to reload)
```
A new video behind the headline (`admin-hero.tsx`, `video-file.ts`):
```
file -> readVideo: does this browser play it, size, length, first frame -> picture (WebP), sky color, light or dark words
     -> preview on a computer and a phone, all still in the browser
"add to the list" -> sendFile per file -> POST /api/admin/hero/upload?kind=picture|video -> id
                  -> the scene stands in the list, nobody else sees it
"save"            -> POST /api/admin/hero {order, scenes} -> the landing shows it, files no scene has any more are deleted
```
Polling: `Network`/`AdminRollout` every 3 s, `Observe` 5 s, `useDatabases` (which databases every server reaches) 15 s, `AdminMetrics` 60 s, each with an `active` flag or `AbortController`. `AdminMail` asks every 2 s, but only while a check runs, and goes on after an answer that got lost.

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
- Browser storage: (unclear: none seen in the parts; not searched exhaustively).
- `AdminPanel` keeps `settings.language` (admin UI language) and `editing` (landing text language) separate.
- Landing save stores only the difference from `defaultContent` (`changedFrom`). The scenes behind the headline are saved apart from it, as a whole list.

## 5. Threads and locks

Browser JavaScript is single-threaded; there are no locks. The real risk is a late answer arriving after the component is gone or after a newer request. Pollers use an `active` flag or `AbortController`. Several loaders start in `window.setTimeout(..., 0)` to avoid setting state synchronously in an effect.

## 6. Failure and recovery

- Every `fetch` is in `try/catch`; a network failure becomes a "failed" message with `role="status"` or `role="alert"`.
- Optimistic updates (`pickTransport`, `openRequests`, `turnTrial`) roll back; server-answer updates (`move`, `save`) change nothing on failure.
- `Revenue` returns `null` on failure, so the card vanishes silently.
- Paged lists (`PlanRequests`, `PreRegistrations`) reload pages 0..current after each change. `AdminMail` goes back to the first page, the answer of a change has it.
- Fallback texts for some errors are hard-coded English.

## 7. Security boundaries

- Layer 1: `src/proxy.ts` checks `adminState` for the paths `/<admin>` and `/<admin>/<known tab>`; failure shows the usual 404 (a guess looks like a typo).
- Layer 2: each `page.tsx` calls `adminState` again and `notFound()` on null.
- Second step: when `state.secondStep === false`, each tab `page.tsx` calls `redirect` to `/<admin>`, and the root `page.tsx` draws `SecondStepGate` (`second-step-gate.tsx`) instead of the panel: a card with the texts `secondRequired` and `secondRequiredText`, `AdminSecurity` (its `onEnabled` prop tells the gate that the step is on) and then a button (`secondContinue`) that reloads the page. Nothing else of the admin side opens until then; the server refuses the routes anyway.
- Layer 3: the backend checks the header `X-Ansekai-Admin` plus the signed-in admin session on each `/api/admin/*` route (`kAdminHeader`, `ansekai::site::admin_of` in `backend/src/site/site.cpp`). The frontend is never trusted alone. An admin without a second step gets nothing from `admin_of` (404); only `/api/admin/state` (answers `secondStep: false`) and the second-factor routes still work for it.
- What `readVideo` checks is for the admin's comfort. The server looks at the size and the first bytes of every file and at every field of a scene itself.
- `page.tsx` sets `robots: { index: false, follow: false }`.
- `dangerouslySetInnerHTML` is used for the docs markdown preview; safety depends on `renderMarkdown` (outside this module).
- The second-factor routes and alert test are listed specially in the backend (`/api/admin/second-factor`, `/api/admin/alerts/test`); (unclear: exact meaning of that list, it is in site.cpp).
- Destructive buttons often have no confirm (incidents, listings, servers, rejects). `cancelPlan` uses `window.confirm`; network actions, docs delete, and in `AdminMail` turning the addresses off, stopping a developer and taking a name away use `ConfirmDialog`.
- The key for Amazon never comes to this page, only the region and the domain. What needs rights in the AWS account, like lifting a stop of Amazon, is a command to copy and not a button.

## 8. Performance limits

- Small data; costs come from polling (3 s, 5 s, 60 s) and from the reload-all-pages pattern in paged lists.
- Users search is debounced 200 ms.
- Nothing is cached: reads use `cache: "no-store"`.
- A video has 16 MB at most, its picture is made in the browser and is under 1.9 MB. Files are sent one after the other.

## 9. How it is tested

There are no test files inside this folder. The backend end-to-end tests that call `/api/admin/...` are in `backend/tests/e2e/`: `website.py` (`test_hero` covers the scenes), `alerts.py`, `operations.py`, `network.py`, `metrics.py`, `billing.py`, `security.py`, `oauth.py`, `faults.py`, `native.py`, `jams.py`, `ready_mail.py` (the page Mail), and `harness.py` (helper). (unclear: which assertions cover which tab.) The frontend code is checked by TypeScript and ESLint (`frontend/eslint.config.mjs`) (unclear: not run here).

## 10. How to add or change

1. New tab: add to `type Tab` and the `SideMenu` groups in `admin-panel.tsx`; add `words.<tab>` and `words.<tab>Text` (en and tr) in `@/lib/i18n`; extend the title/lead ternaries; render `{tab === "<tab>" && ...}`; copy a `page.tsx` into `[admin]/<tab>/`; **also add the tab name to `adminPages` in `src/proxy.ts`**, or the proxy will not guard it; add the backend route.
2. New setup card: copy `AdminAlerts` (props `words`, `adminPath`; fetch on mount; return `null` until loaded), add texts, place it in the setup block.
3. New alert channel: field in `type Alerts`, state, input, `save` body, error code in the `errors` map, `names` map in `test()`.
4. New graph: key in server metric points, `chart(...)` call in `admin-metrics.tsx`, formatter from `@/lib/metrics`.
5. New user-menu item: `onX` prop in `AccountActions`, `role="menuitem"` button, async function in `Users` posting to `/api/admin/users/<x>` and bumping `version`.
6. New incident or store kind: extend the type and list (`incidents.tsx` or `operations.tsx`), add words and CSS `data-kind`, and update the server checker.
7. New setting of a scene of the landing: `SavedScene` and `sceneOf` in `src/lib/hero.ts`, `Settings` and `insert` in `admin-hero.tsx`, `hero::read` in `backend/src/site/hero.cpp`.
8. Always send `X-Ansekai-Admin`, add both languages, and copy the unmount guard for any poller.
