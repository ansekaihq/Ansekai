# frontend-dashboard-game-mail

## What it is

Ansekai is a game backend. A developer registers a game in the Ansekai dashboard (a Next.js web app in `Ansekai/frontend`). This module is the **Mail page of one game**: the screens `/dashboard/games/<gameId>/mail` and `/dashboard/games/<gameId>/mail/<templateId>`.

A game writes to its players from its own address. On the first screen the developer connects mail accounts (the SMTP server of a provider, a user name and a password), sends a test, sees how many mails went out today, keeps the list of templates and picks the color and the logo of the mails with codes. On the second screen a **template** is put together from parts, with a preview beside it.

Plain words:

- **SMTP**: the protocol a mail provider takes mails with. The provider gives a server name, a port, a user name and a password.
- **Address** or **account**: one connected mail account of a game, like `no-reply@yourgame.com`.
- **Main address**: the one that sends the codes of the players (forgotten password, proving and changing the email). Code that names no address sends from it too.
- **Template**: a mail made of parts (heading, text, button, code box, picture, line, space) with **parameters** like `{player}` that the code of the game fills in.
- **Proven email**: a player typed a code from a mail, so the mailbox is really theirs. Only these players get the mails of templates.

## Where it sits

```
browser (the owner of the game)
   |  page load                                   |  fetch
   v                                              v
page.tsx, [templateId]/page.tsx  --getGame-->  main backend
   |                                              ^
   v  gameId, templateId                          |  /api/game/mail...  (next.config.ts rewrites /api/:path* to the backend)
MailAccounts, MailTemplates > MailLook, Designer -+  backend/src/game_mail/routes.cpp
```

- Callers: Next.js routing. The game menu links here through the `mail` entry of `gameModules` in `@/lib/modules`, with the icon `mail` of the side menu.
- It calls: `getGame` from `@/lib/auth`, `timeAgo` from `@/lib/format`, the shared UI `ConfirmDialog`, `Segmented` and `Select`, and the routes below `/api/game/mail`: `GET /api/game/mail`, `POST save`, `delete`, `main`, `test`, `GET test`, `GET templates`, `GET template`, `POST template/save`, `template/delete`, `look`, `image`, `preview`.
- Who uses it: `kumi-area.tsx` takes the types `Account` and `Listed` from here for its Send mail nodes, as types only.
- The server side is in [backend-game-mail](../backend-game-mail/README.md). What code writes to send a mail (`ansekai.mail.send`) and the node of Kumi are in [frontend-dashboard-game-root](../frontend-dashboard-game-root/README.md) and [frontend-kumi](../frontend-kumi/README.md).

## Files

| file | what it holds | details |
|---|---|---|
| `page.tsx` | server page of the first screen: title, subtitle, the two components | [part-1.md](part-1.md#pagetsx-the-server-page-of-mail) |
| `mail-accounts.tsx` | the connected addresses: list, dialog to connect and edit, test, main address | [part-1.md](part-1.md#mail-accountstsx-the-connected-addresses) |
| `words.ts` | the texts for refused saves and failed mails, a first guess for the mails of a day | [part-1.md](part-1.md#wordsts-what-the-codes-of-the-server-mean) |
| `mail-templates.tsx` | the list of templates and how many players can get them | [part-1.md](part-1.md#mail-templatestsx-the-list-of-templates) |
| `mail-look.tsx` | color and logo of the mails with codes, with a preview | [part-1.md](part-1.md#mail-looktsx-the-look-of-the-mails-with-codes) |
| `templates.ts` | types of a template, names of parts and parameters, error texts, the three starters, the guard of a preview | [part-1.md](part-1.md#templatests-what-a-template-is-made-of) |
| `picture.ts` | turns any picture into a small PNG in base64 | [part-1.md](part-1.md#picturets-a-small-png-from-any-picture) |
| `mail.module.css` | styles of the first screen, imported as `own` | [part-1.md](part-1.md#mailmodulecss-the-styles-of-the-first-screen) |
| `[templateId]/page.tsx` | server page of the designer with the way back | [part-2.md](part-2.md#pagetsx-the-server-page-of-the-designer) |
| `[templateId]/designer.tsx` | the designer: name, subject, parts, parameters, look, preview, save, test | [part-2.md](part-2.md#designertsx-the-designer) |
| `[templateId]/designer.module.css` | styles of the designer | [part-2.md](part-2.md#designermodulecss-the-styles-of-the-designer) |

Both screens also use the shared `../game.module.css` (imported as `styles`). The folder has no test files.

Source folder: [mail/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.md). Turkish: [README.md](../../tr/frontend-dashboard-game-mail/README.md).

## Key concepts

- **The password goes one way.** It is typed into the form and sent to the server, no answer has it. An edit with an empty password keeps the saved one, as long as server, port and user name stay the same.
- **The server writes the HTML.** The panel sends parts and parameters and shows what comes back in a frame that runs nothing. The preview is made by the same code as the mail.
- **A test is two requests.** The first puts a mail in line and gives a number, the page then asks for that number until the mail is sent or refused.
- **Codes of the server become words.** `saveErrors`, `templateErrors` and the stages in `words.ts` say what went wrong and what to do.
- **The answer is the page.** After a save, a delete or a change of the main address the server answers with the whole list, and the page shows that.
- **Limits here are only for comfort.** The server checks every field again.

## Reading order

1. This README, then "How it works" in [part-1.md](part-1.md#how-it-works-from-start-to-finish).
2. `page.tsx`, `mail-accounts.tsx`, `words.ts`.
3. `templates.ts`, `mail-templates.tsx`, `mail-look.tsx`, `picture.ts`.
4. [part-2.md](part-2.md): the designer.
5. ARCHITECTURE.md for flows, failures and "how to change" recipes.
