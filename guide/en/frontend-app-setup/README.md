# frontend-app-setup: the setup wizard (`/setup`)

## What it is

Ansekai is a game backend you run on your own machines. This module is the **first screen** of a brand new server: a small step-by-step wizard at `/setup`. It lives in `Ansekai/frontend/src/app/setup` and is built with Next.js (React, App Router).

A server has one of two roles:

- **main**: the server with the website, the admin panel and the account database. The wizard creates the first admin account here.
- **node**: an extra server that only runs games and joins a main's network. The wizard asks only for a join code and the name of the server.

The wizard asks one question per screen. It sends **nothing** to the backend until the last step. Then it calls `POST /api/setup`.

Tsunagi (the io_uring network engine) and Kura (the object store) are not used by this module. It is only a web form.

## Where it sits

```
browser --> proxy.ts (frontend/src) --> SetupPage (page.tsx) --> SetupForm (setup-form.tsx)
                                                                   |
                                  POST /api/setup  <---------------+  (finish / join)
                                  POST /api/account/email/code  <--+  (verify)
                                  POST /api/account/email  <-------+  (resend)
                                        |
                                        v
                          backend/src/site/site.cpp  (the C++ backend)
```

- **Who calls it:** Next.js, when someone opens `/setup`. `proxy.ts` decides first who may see it (only this machine, only before setup). `robots.ts` lists `/setup` as disallowed.
- **What it calls:** three backend routes (above), plus `Logo`, `Arrow`, `SwitchRow` from `@/components/ui` and the texts in `@/lib/i18n`.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `Ansekai/frontend/src/app/setup/page.tsx` | page shell: `metadata`, `SetupPage()`, `Setup()` | [part-1.md, page.tsx](part-1.md#ansekaifrontendsrcappsetuppagetsx--the-page-shell-of-setup) |
| `Ansekai/frontend/src/app/setup/setup-form.tsx` | the whole wizard: types `Access`, `Role`, `Step`; constants `flows`, `welcome`; component `SetupForm({ needsToken })` and its handlers `go`, `chooseAccess`, `checkAdmin`, `finish`, `verify`, `resend`, `join`, value `address` | [part-1.md, setup-form.tsx](part-1.md#ansekaifrontendsrcappsetupsetup-formtsx--the-whole-wizard-client-component) |
| `Ansekai/frontend/src/app/setup/setup.module.css` | styles of the wizard (card, steps, progress dots, animated welcome letters, choices, address box) | [part-1.md, setup.module.css](part-1.md#ansekaifrontendsrcappsetupsetupmodulecss--styles-of-the-wizard) |
| `Ansekai/frontend/src/app/setup/ARCHITECTURE.md` | how the parts fit, data flows, failures, security, recipes | [ARCHITECTURE.md](../../../frontend/src/app/setup/ARCHITECTURE.md) |

Useful anchors inside part 1: [How it works from start to finish](part-1.md#how-it-works-from-start-to-finish), [Settings, constants and limits](part-1.md#settings-constants-and-limits), [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it).

## Key concepts

- **Step**: one screen. Main: `welcome, language, role, admin, access, verify, done`. Node: `welcome, language, role, node, done`.
- **Role**: `main` or `node` (see above).
- **Access**: `local` (only this machine) or `public` (the internet). Sent as the boolean `public`.
- **Landing**: the public front page of the site. Its switch follows the access choice until the user touches it (`landingTouched`).
- **Ticket**: a token the backend returns when it sent an email code. The `verify` step sends it back with the code.
- **adminPath**: the secret URL path of the admin panel, returned by the backend. Shown on the final screen.
- **Region**: free text like "Europe", where this server lives. Typed on the `games` step, beside the question whether new games open on this server, and sent at the end.
- **Setup code**: the code `install.sh` printed for a new server (`ANSEKAI_SETUP_TOKEN`). The `role` step asks for it, without it the setup doesn't finish.
- **Join code**: what lets a node into a main's network, once and within an hour. The admin makes it on the Network page of the main.

## Reading order for a newcomer

1. This README.
2. [part-1.md "What this part is" and "How it works from start to finish"](part-1.md#what-this-part-is).
3. [ARCHITECTURE.md](../../../frontend/src/app/setup/ARCHITECTURE.md), for flows and failures.
4. Open `setup-form.tsx` and read `SetupForm()` next to part-1.md.
5. [Things that bite](part-1.md#things-that-bite) and [How to change it](part-1.md#how-to-change-it) before editing.
