# frontend-app-login: the sign in page

## What this module is

Ansekai is the game backend platform. Its web panel (the "frontend") is a Next.js app. This module is the `/login` page of that panel. It is the one page where a person signs in, creates an account, asks for a new password, or types a second-factor code (a code from an authenticator app).

The folder is `Ansekai/frontend/src/app/login`. It has four files: a server page, a client form, the code boxes of the second-factor step and a CSS module.

## Where it sits in the system

- Who calls it: a browser that opens `/login`. Other pages and the backend send people here: the dashboard and other guarded pages redirect to `/login` (see `frontend/src/proxy.ts`), and the Google sign in comes back to `/login?error=...` or `/login?second=...`. A program (OAuth / MCP client) can send a user with `?next=/connect?request=<id>`.
- What it calls on the server side: `getCurrentUser()` from `@/lib/auth`, `getSite()` from `@/lib/site`, the dictionary `dictionaries` from `@/lib/i18n`, `safeReturn` from `@/lib/return-to`, and the `Logo` component.
- What it calls in the browser: only the backend auth routes with `fetch`: `/api/auth/login`, `/api/auth/register`, their `/code` routes, `/api/auth/login/second`, `/api/auth/forgot`, `/api/auth/reset`, and a plain link to `/api/auth/google`. It never talks to the database. It uses `irisNavigate` (page transition) to leave.

## File to part map

| File | What it holds | Where in the parts |
|---|---|---|
| [`page.tsx`](../../../frontend/src/app/login/page.tsx) | server page: `metadata`, `LeaveIfSignedIn`, `Form`, `LoginPage` | [part 1](part-1.md#ansekaifrontendsrcapploginpagetsx--server-page-guard-settings-layout) |
| [`auth-form.tsx`](../../../frontend/src/app/login/auth-form.tsx) | client form: types `Mode`, `Step`, `Answer`; `AuthForm`, `changeMode`, `changeStep`, `send`, `submit`, `submitCode`, `submitForgot`, `sendAgain`, `passwordField`, `errorLine` | [part 1](part-1.md#ansekaifrontendsrcapploginauth-formtsx--the-whole-sign-in--sign-up--reset--code-form) |
| [`second-step.tsx`](../../../frontend/src/app/login/second-step.tsx) | second-factor step pieces: `CodeBoxes` (six boxes over one input, sends at the sixth digit), `CodeWindow` (seconds left of the 30 s TOTP window). The [unlock screen](../frontend-app-admin/part-3.md#unlocktsx--opening-the-admin-side) of the admin side uses both | [part 1](part-1.md#ansekaifrontendsrcapploginsecond-steptsx--six-code-boxes-and-the-30-second-window) |
| [`login.module.css`](../../../frontend/src/app/login/login.module.css) | styles of the page (layout, mascot, card, tabs, fields, code input, code boxes and window, done card) | [part 1](part-1.md#ansekaifrontendsrcapploginloginmodulecss--styles-of-the-login-page) |

Also in part 1: [settings and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). The architecture view is in [ARCHITECTURE.md](../../../frontend/src/app/login/ARCHITECTURE.md).

## Key concepts

- **Server component vs client component**: `page.tsx` runs on the server; `auth-form.tsx` has `"use client"` and runs in the browser.
- **Step**: which card is shown: `form`, `code`, `forgot`, `reset`, `second`. Plus the "waiting" card when `waitingFor` is set.
- **Ticket**: a token the backend gives after a step that needs a code. It is sent back with the code.
- **Second factor**: an extra code from an authenticator app for accounts that have one. The step takes it in six boxes and sends at the sixth digit; a recovery code (one of the 10 saved ones) has its own switch.
- **TOTP window**: an app code lives 30 seconds by the clock; `CodeWindow` shows how many are left.
- **Pre-registration**: a site mode where sign up only leaves a request (HTTP 202), no session.
- **Return address**: a `next` value that passes `safeReturn` (only `/connect?request=<uuid>`, `/jam/<name>` with or without `?code=`, and `/dashboard/jams` with or without `?jam=` and `&code=`). Kept in `sessionStorage` under `returnKey`.
- **Iris**: the panel page transition. `irisNavigate` leaves by code.
- **Dictionary**: all texts come from `words` (`Dictionary["login"]`, English and Turkish).

## Reading order for a newcomer

1. This file.
2. [ARCHITECTURE.md](../../../frontend/src/app/login/ARCHITECTURE.md) for the picture.
3. Part 1, section "How it works from start to finish".
4. `page.tsx` (small), then `auth-form.tsx`, starting with `send`.
5. Part 1 "Things that bite" before you change anything.
6. `frontend/src/lib/return-to.ts` for the redirect guard.
