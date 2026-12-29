# frontend-dashboard-account (index)

## What it is
Ansekai is a game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. This module is the page `/dashboard/account`. It is where a signed-in person manages their own account, not one game. It shows Profile (name and picture), Email, Telegram, Notifications, Connected apps, Plan and, when billing is on, the spend limit.

The page is a server component: it loads the user on the server. The cards that need clicks and forms are client components (marked `"use client"`). They call the backend with relative `/api/...` URLs. The Next app proxies those to the Ansekai server (outside this module).

## Where it sits
- Who calls it: Next's router for the URL `/dashboard/account`. Links to it come from `dashboard/dashboard-nav.tsx`, `dashboard/layout.tsx` (avatar link) and `components/billing/spend-limit.tsx`.
- What it calls: `getCurrentUser`, `getBilling`, `getGames` from `@/lib/auth`; `siteOrigin` from `@/lib/site`; the shared `Notifications` and `SpendLimit` components; `ownPlan` and `freePlan` from `@/lib/plans`; `initials` from `@/lib/initials`; `AppMark` from `@/components/ui/app-mark`; and the backend routes `/api/account/*` and `/api/oauth/apps*`.

## Files
| File | What it holds | Where to read |
|---|---|---|
| `page.tsx` | Server page, `metadata`, `Account`, `AccountPage` | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountpagetsx--the-server-page-that-assembles-the-cards) |
| `profile-card.tsx` | `kSide`, `problems`, `square`, `ProfileCard` (name and avatar) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountprofile-cardtsx--name-and-picture) |
| `email-card.tsx` | `problems`, `EmailCard` (two-step email change) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountemail-cardtsx--change-the-email-with-codes) |
| `telegram-card.tsx` | `Telegram` type, `TelegramCard` (link, unlink, polling) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccounttelegram-cardtsx--link-the-account-to-telegram) |
| `connected-apps.tsx` | `App` type, `ConnectedApps` (list and revoke OAuth apps) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountconnected-appstsx--oauth-apps-the-account-allowed) |
| `docs-address.tsx` | `DocsAddress` (the address of the docs for AI assistants, with a copy button) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountdocs-addresstsx--the-docs-for-an-ai-assistant) |
| `account.module.css` | Styles for all cards | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountaccountmodulecss--styles-not-in-the-chunk-one-line) |

Settings, constants and traps are at the end of [part-1](part-1.md#settings-constants-and-limits).

## Key concepts
- Server component vs client component: the page reads data on the server; cards act in the browser.
- Ticket: a short-lived opaque token the server returns after mailing a code. The browser sends it back with the typed code.
- `hasPassword`: decides the email flow. Without a password, a code is also sent to the current email.
- `problems` maps: server error codes to messages. Unknown codes show a generic text.
- `router.refresh()`: re-runs the server component so the header name and avatar update.
- OAuth app: a program (for example an assistant using the MCP server at `/mcp`) the account allowed to act for it.
- Telegram link: the card opens a bot chat with a one-time code and polls until linked.

## Reading order
1. [part-1](part-1.md) section "How it works from start to finish".
2. `page.tsx`, then `profile-card.tsx`.
3. `email-card.tsx` (the hardest flow).
4. `telegram-card.tsx`, then `connected-apps.tsx`.
5. "Things that bite" and "How to change it" at the end of part-1.
6. The architecture overview: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/account/ARCHITECTURE.md).
