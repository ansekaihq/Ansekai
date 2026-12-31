# Architecture: dashboard root

Detail per function: [part-1.md](../../../../guide/en/frontend-dashboard-root/part-1.md). Index: [README.md](../../../../guide/en/frontend-dashboard-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `layout.tsx` (server): shell. Three async components `Chrome`, `HeldNotice`, `PlanNotice`, each inside `<Suspense>`.
- `page.tsx` (server): `Overview` loads user, games, regions, renders greeting, `GamesPanel`, plan card.
- `games-panel.tsx` (client): list and create dialog. Gets all data as props.
- `dashboard-nav.tsx` (client): links, marks current page with `usePathname`.
- `sign-out-button.tsx` (client): POST logout, then `irisNavigate("/")`.
- `dashboard.module.css`: styles for all of them.

```
GET /dashboard
 DashboardLayout
   header: Logo, Suspense(Chrome -> DashboardNav, avatar link, SignOutButton)
   main:   Suspense(HeldNotice, PlanNotice), children = DashboardPage -> Suspense(Overview)
   ReturnAfterSignIn (client; takeReturn() from sessionStorage, location.replace)
 Overview: getCurrentUser -- none --> redirect("/login")
           Promise.all(getGames, getRegions) -> GamesPanel props
```

## Data flows

Create a game:

```
click "Create game" -> open(): reset form, choose region, showModal(), timePing(probe) per region
submit -> POST /api/games {name, region?}
   ok    -> dialog.close(), router.refresh() -> server components re-run -> new list
   error -> errorMessages[code] or defaultError
   throw -> "Can't reach the server. Check your connection."
```

Sign out: `SignOutButton` -> POST `/api/auth/logout` -> (finally) `irisNavigate("/")` -> event `ansekai:iris` -> iris transition -> `router.replace` + `router.refresh()`.

## State and where it lives

- Memory (browser): in `GamesPanel`: `name`, `region`, `error`, `pending`, `pings`, dialog ref. In `SignOutButton`: `pending`.
- Database: none here. Accounts and games live in main; this module reads them through `@/lib/auth`.
- Files / browser storage: `sessionStorage` only through `takeReturn()` (saved return address, read and removed once).
- Nothing is cached: `getCurrentUser` fetches `/api/auth/me` with `cache: "no-store"`, so one page load can call it several times (`Chrome`, `HeldNotice`, `PlanNotice`, `Overview`).

## Threads and locks

None. Server components run per request; client components run on the browser's single thread. Pings in `open()` run concurrently without waiting and each writes its own result into `pings`.

## Failure and recovery

- No user: `Overview` redirects to `/login`; the notices and avatar render nothing.
- `getGames()` throws if main answers non-OK (unclear: which error boundary catches it; none in this folder). `getRegions()` returns an empty list on failure, and only regions with a server that takes new games; `open: false` in its answer means that there is none, then the panel says so in place of the button.
- Create game errors are shown in the dialog and the user can retry. `pending` always resets.
- Logout always navigates away, even if the request failed.
- A game with `pending` stays until a later refresh (no polling here).

## Security boundaries

- Trusts: the visitor's cookie is sent to main; main decides who the user is. Data from `getCurrentUser` is used for display only.
- Checks in this module: only UI hints (`full` game limit, `maxLength` 60, disabled down regions). The server enforces name, limit and region rules.
- Avatar is a plain `<img>` of a cookie-protected URL. Text from the API is rendered by React (escaped).
- Admin link appears only when `adminPath` is set; the real protection is elsewhere (unclear: not in this module).

## Performance limits

Slow parts are wrapped in `<Suspense>` so the shell streams first. Repeated `/api/auth/me` calls are the main cost. Ping per region: warm-up plus 3 rounds in `@/lib/ping`. List is rendered in full (no paging).

## Tests

(unclear: no test file for this folder was found by search; `*.test.*` and `*.spec.*` have no match mentioning dashboard.)

## How to add / change

1. Nav link: add to `links` in `dashboard-nav.tsx`, add the label to `dashboard` in `@/lib/i18n` (English and Turkish), create the route folder.
2. Create-game error: add the code to `errorMessages` in `games-panel.tsx`; backend must return `{ error: "code" }`.
3. Banner: new async component in `layout.tsx` like `PlanNotice`, words in `@/lib/i18n`, place it in the `<Suspense>` in `DashboardLayout`.
4. Plan card: edit `Overview` in `page.tsx`; name and price come from `ownPlan(user)` in `@/lib/plans`, which is `planInfo` of the user.
5. Dialog field: add state, input, JSON body field in `submit`, and backend handling.
