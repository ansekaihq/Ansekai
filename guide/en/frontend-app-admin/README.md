# frontend-app-admin: module index

## What it is

Ansekai is a backend for games (accounts, rooms, scripts, data). It has a website, and the website has a hidden admin area. This module is that admin area. It lives in `Ansekai/frontend/src/app/[admin]`.

`[admin]` is a Next.js dynamic folder name. The real first part of the URL is a secret word chosen at setup, called the admin path (`adminPath` in the code). Without the right path (and a signed-in admin) the visitor sees a normal 404 page.

The code is React (Next.js). Most files are client components (`"use client"`): each one draws a tab or a card, loads its own data and posts changes back, both with `useAdmin()`. Small server components (`page.tsx`, all through `AdminPage`) only check the admin and hand over the first state.

Words used here: **main** = the one server that owns accounts and settings. **node** = an extra server that runs rooms for the main. **member** = the main or a node. **room** = one running match. **Paddle** = the payment company. **landing** = the public front page. **plan** = a subscription level. **Tsunagi** = the io_uring network engine under the servers (this module never talks to it). **Kura** = the object store. **Kumi** = the visual/Luau scripting.

## Where it sits

```
browser
  |  GET /<adminPath>/<tab>
  v
frontend/src/proxy.ts  --asks backend /api/admin/state--> 404 if not admin
  v
[admin]/<tab>/page.tsx (server) --adminState / adminNetwork (src/lib/site-fetch.ts)--> backend
  v
AdminPanel (client) --useAdmin() /api/admin/... + header X-Ansekai-Admin--> Next rewrite /api/* --> backend (C++, src/site/site.cpp and others)
```

- Who calls it: the Next.js router, after `src/proxy.ts` lets the request pass.
- What it calls: `adminState` and `adminNetwork` in `@/lib/site-fetch`, the dictionary in `@/lib/i18n`, helpers in `@/lib/metrics`, shared UI in `@/components/ui`, and more than sixty routes under `/api/admin/...` on the backend.

Its architecture is in [ARCHITECTURE.md](../../../frontend/src/app/%5Badmin%5D/ARCHITECTURE.md). The Turkish version of this page is [README.md](../../tr/frontend-app-admin/README.md).

## File table

| file | what it holds | where |
|---|---|---|
| `[admin]/admin-panel.tsx` | The shell: side menu, tabs site/setup/landing/network/users/observe/stats, `Network`, `Users`, `Observe`, `Field` | [part](part-1.md#ansekaifrontendsrcappadminadmin-paneltsx--the-shell-of-the-whole-admin-area) |
| `[admin]/admin-alerts.tsx` | Alert channels (email, Telegram, Discord) card | [part](part-1.md#ansekaifrontendsrcappadminadmin-alertstsx--where-server-problems-are-sent-email-telegram-discord) |
| `[admin]/admin-email.tsx` | Admin email change with a mailed code; `AdminEmailMissing` on every tab while there is none | [part](part-1.md#ansekaifrontendsrcappadminadmin-emailtsx--the-admins-own-email-changed-with-a-mailed-code) |
| `[admin]/admin-hero.tsx` | The videos behind the headline of the landing: which are shown, their order, new ones | [part](part-1.md#ansekaifrontendsrcappadminadmin-herotsx-the-videos-behind-the-headline-of-the-landing) |
| `[admin]/admin-legal.tsx` | Legal seller data card | [part](part-1.md#ansekaifrontendsrcappadminadmin-legaltsx--who-sells-through-this-site) |
| `[admin]/admin-metrics.tsx` | Graphs of one server (`kRanges`, 60 s polling) | [part](part-1.md#ansekaifrontendsrcappadminadmin-metricstsx--graphs-of-one-server) |
| `[admin]/admin-payments.tsx` | Paddle on/off, sandbox or production | [part](part-1.md#ansekaifrontendsrcappadminadmin-paymentstsx--paddle-onoff-sandbox-or-production) |
| `[admin]/admin-rollout.tsx` | Signed release rollout to nodes | [part](part-1.md#ansekaifrontendsrcappadminadmin-rollouttsx--roll-a-signed-release-out-to-the-nodes) |
| `[admin]/admin-servers.tsx` | Join codes, databases of each server, login of ScyllaDB | [part](part-1.md#ansekaifrontendsrcappadminadmin-serverstsx--join-codes-the-databases-of-each-server-and-the-login-of-scylladb) |
| `[admin]/admin-use.tsx` | Use of accounts on the servers: since when each counts, what waits, who is over its plan | [part](part-1.md#ansekaifrontendsrcappadminadmin-usetsx--what-accounts-use-on-the-servers) |
| `[admin]/admin-office.tsx` | After a restore: what the main looks up, what waits and what the admin decides | [part](part-1.md#ansekaifrontendsrcappadminadmin-officetsx--after-a-restore) |
| `[admin]/admin-security.tsx` | Second factor (authenticator app) for admin login | [part](part-1.md#ansekaifrontendsrcappadminadmin-securitytsx--second-step-for-the-admin-login-authenticator-app) |
| `[admin]/second-step-gate.tsx` | The page of an admin without a second step: `AdminSecurity` plus a continue button | [part](part-1.md#ansekaifrontendsrcappadminsecond-step-gatetsx--the-page-an-admin-without-a-second-step-sees) |
| `[admin]/video-file.ts` | Reads a video before it is sent (`readVideo`) | [part](part-1.md#ansekaifrontendsrcappadminvideo-filets-what-the-panel-finds-out-about-a-video-before-it-is-sent) |
| `[admin]/docs-editor.tsx` | Editor for the public docs pages | [part](part-2.md#ansekaifrontendsrcappadmindocs-editortsx--editor-for-the-pages-of-the-public-docs-site) |
| `[admin]/game-picker.tsx` | Game picker for the landing page | [part](part-2.md#ansekaifrontendsrcappadmingame-pickertsx--picker-for-the-games-shown-on-the-landing-page) |
| `[admin]/incidents.tsx` | Outages, maintenance, notices for the public status | [part](part-2.md#ansekaifrontendsrcappadminincidentstsx--outages-maintenance-and-notices-for-the-public-status) |
| `[admin]/operations.tsx` | SDK store versions, AWS costs, paid servers, `StoresBehind` | [part](part-2.md#ansekaifrontendsrcappadminoperationstsx--sdk-store-versions-aws-costs-and-paid-servers) |
| `[admin]/plan-requests.tsx` | Decide on plan requests | [part](part-2.md#ansekaifrontendsrcappadminplan-requeststsx--decide-on-requests-for-a-plan) |
| `[admin]/jams.tsx`, `jam-details.tsx`, `jam-editor.tsx`, `jam-give.tsx`, `jam-gifts.tsx`, `jam-parts.tsx`, `jam-tools.ts`, `copy-button.tsx` | The page Game Jams: add, edit, link, members, gifts | [frontend-jams](../frontend-jams/part-1.md#the-page-of-the-admin) |
| `[admin]/pre-registrations.tsx` | Let people in while sign-up is gated | [part](part-2.md#ansekaifrontendsrcappadminpre-registrationstsx--let-people-in-while-sign-up-is-gated) |
| `[admin]/revenue.tsx` | Money received through Paddle | [part](part-2.md#ansekaifrontendsrcappadminrevenuetsx--money-received-through-paddle) |
| `[admin]/admin-mail.tsx` | The page Mail: addresses of ours for the mails of games, their check, who sends and who asks for more | [part](part-2.md#ansekaifrontendsrcappadminadmin-mailtsx--addresses-of-ours-for-the-mails-of-games) |
| `[admin]/admin-page.tsx` | What every page of the folder shows: a 404, the unlock screen, the setup of the second step or the panel | [part](part-3.md#admin-pagetsx--what-every-page-shows) |
| `[admin]/admin-calls.tsx`, `change.ts` | `useAdmin()`: every request of the admin side, and the questions for the codes in between | [part](part-3.md#admin-callstsx--every-change-of-the-admin-side) |
| `[admin]/confirm-change.tsx`, `email-first.tsx`, `gate-parts.tsx` | The dialog before a critical change: password, app, mail | [part](part-3.md#confirm-changetsx--the-question-before-a-critical-change) |
| `[admin]/unlock.tsx` | `UnlockScreen` and `UnlockDialog`: opening the admin side | [part](part-3.md#unlocktsx--opening-the-admin-side) |
| `[admin]/forms.tsx` | `Tag`, `Mark`, `Said`, `WaitingCard` of the cards | [part](part-3.md#formstsx--small-parts-of-the-cards) |
| `[admin]/plans.tsx`, `plan-editor.tsx`, `plan-codes.tsx`, `plan-draft.ts` | The page Plans: the list, the editor of one plan, its codes of Paddle | [part](part-3.md#planstsx--the-page-plans) |
| `[admin]/plan-cards.tsx` | The words of the admin on the cards of the landing | [part](part-3.md#plan-cardstsx--the-words-on-the-cards-of-the-landing) |
| `[admin]/plans-context.tsx`, `plan-choice.tsx` | The plans every page knows, and the field that picks one to give | [part](part-3.md#plans-contexttsx-and-plan-choicetsx) |
| `[admin]/*/page.tsx` | The fifteen thin `page.tsx` files (one per tab URL) | [part](part-2.md#thin-tab-pages-pagetsx) |
| `*.module.css` | CSS modules of this folder | [part](part-2.md#css-modules-in-this-folder-used-by-the-files-above) |

## Key concepts

- **Admin path**: the secret URL segment. Also sent in the header `X-Ansekai-Admin` on every admin call.
- **Tab**: one admin page (`site`, `setup`, `landing`, `network`, `users`, `observe`, `stats`, `docs`, `incidents`, `operations`, `plans`, `plan-requests`, `pre-registrations`, `mail`, `jams`). `AdminPanel` shows the right component for the `tab` it is given.
- **Words**: the translation slice `dictionaries[language].admin`, passed as the prop `words`. Languages: en and tr.
- **Card**: a small component on the setup tab (alerts, email, legal, payments, security) or on the landing tab (hero).
- **Gate**: a session opens the admin side with the password, the code of the app and a code by mail, for eight hours.
- **Critical change**: one that asks for all three again. The server decides which ones are.
- **Scene**: a picture and its video behind the headline of the landing.
- **Write-only secrets**: tokens and webhooks are never shown back; empty means keep.
- **Polling**: some tabs refresh by timer (network 3 s, observe 5 s, stats 60 s), mail only while a check runs (2 s).
- **Optimistic update**: change the screen first, undo if the server says no (`pickTransport`, `openRequests`).

## Reading order for a newcomer

1. [Part 1 intro](part-1.md#what-this-part-is) and "How it works from start to finish".
2. One thin `page.tsx` (see [part 2, thin tab pages](part-2.md#thin-tab-pages-pagetsx)).
3. `AdminPanel` in part 1, then a small card such as `AdminLegal`, then `useAdmin()` in [part 3](part-3.md#admin-callstsx--every-change-of-the-admin-side).
4. A paged list such as `PlanRequests` in part 2.
5. "Things that bite" and "How to change it" at the end of each part.
6. The ARCHITECTURE page.
