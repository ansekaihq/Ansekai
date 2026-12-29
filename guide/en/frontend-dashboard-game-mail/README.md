# frontend-dashboard-game-mail

## What it is

Ansekai is a game backend. A developer registers a game in the Ansekai dashboard (a Next.js web app in `Ansekai/frontend`). This module is the **Mail page of one game**: the screens `/dashboard/games/<gameId>/mail` and `/dashboard/games/<gameId>/mail/<templateId>`.

A game writes to its players from an address of its own, or from one it got from Ansekai. On the first screen the developer sees the mails of the game as small pictures: the templates that code sends, and the mails with codes that go out by themselves. The second screen is the **editor**: a mail is put together there, typed right where it stands, in as many languages as the game needs.

The addresses the mails go out from are on the Mail tab of the settings, see [frontend-dashboard-game-settings](../frontend-dashboard-game-settings/part-2.md).

Plain words:

- **Template**: a mail made of parts (heading, text, button, code box, picture, QR code, line, space) with **parameters** like `{player}` that the code of the game fills in.
- **Row**: the parts of a mail stand in rows, up to three beside each other.
- **QR code**: a picture the camera of a phone reads. It holds a link or a code of letters and digits. With a parameter in it every player gets one of their own.
- **Components**: what belongs to one part: its text, its box, its link, its place. The word is the one of game engines.
- **First language**: the language of a template that has all of its texts. Others may miss some.
- **Mail with a code**: the mail for a forgotten password, for proving an email and for a new email. Its words are the ones of the server, its look belongs to the game.
- **Address** or **account**: where the mails of a game come from. It is a connected mail account, like `no-reply@yourgame.com`, or a name the game got from Ansekai, like `yourgame@ansekai.games`. The **main** one sends the codes.
- **Tester**: somebody who said yes to test mails of this developer. A test from an address of Ansekai goes to nobody else.
- **Proven email**: a player typed a code from a mail, so the mailbox is really theirs. Only these players get the mails of templates.

## Where it sits

```
browser (the owner of the game)
   |  page load                                   |  fetch
   v                                              v
page.tsx, [templateId]/page.tsx  --getGame-->  main backend
   |                                              ^
   v  gameId, templateId                          |  /api/game/mail...  (next.config.ts rewrites /api/:path* to the backend)
MailTemplates, OpenEditor > Editor ---------------+  backend/src/game_mail/routes.cpp
```

- Callers: Next.js routing. The game menu links here through the `mail` entry of `gameModules` in `@/lib/modules`, with the icon `mail` of the side menu.
- It calls: `getGame` from `@/lib/auth`, `contrast` and `lettersOn` from `@/lib/color`, the shared UI `ConfirmDialog`, `Select` and `ColorPicker`, `encode` of the library `uqr` for the QR codes in the panel, and the routes below `/api/game/mail`: `GET /api/game/mail`, `GET templates`, `GET template`, `POST template/save`, `template/delete`, `codes/save`, `GET image`, `POST image`, `preview`, `test`, `GET test`. For the testers `GET /api/mail/ready`, through `askReady` of the settings.
- Who uses it: `../settings/mail-accounts.tsx` and `ready-address.tsx` take the words of the server from `words.ts`. `../kumi-area.tsx` takes the type `Listed` and `languageName` from `templates.ts` for its Send mail nodes. The other way round, this folder takes the type `Account` from `../settings/mail-accounts`, `askReady` from `../settings/ready` and `PickTester` from `../settings/pick-tester`.
- The server side is in [backend-game-mail](../backend-game-mail/README.md). What code writes to send a mail (`ansekai.mail.send`) and the node of Kumi are in [frontend-dashboard-game-root](../frontend-dashboard-game-root/README.md) and [frontend-kumi](../frontend-kumi/README.md).

## Files

| file | what it holds | details |
|---|---|---|
| `page.tsx` | server page of the first screen: title, subtitle, the list | [part-1.md](part-1.md#pagetsx-the-server-page-of-mail) |
| `mail-templates.tsx` | the templates and the mails with codes as cards, and the note why no mail goes out | [part-1.md](part-1.md#mail-templatestsx-the-templates-and-the-mails-with-codes) |
| `mail-view.tsx` | draws a mail in the panel, small in the list and whole in the editor | [part-1.md](part-1.md#mail-viewtsx-a-mail-drawn-in-the-panel) |
| `fonts.ts` | the fonts of a mail by their names | [part-1.md](part-1.md#fontsts-the-fonts-of-a-mail) |
| `qr-picture.tsx` | draws a QR code in the panel, with its shapes, colors and logo | [part-1.md](part-1.md#qr-picturetsx-a-qr-code-drawn-in-the-panel) |
| `templates.ts` | types of a mail, how a part looks at first, languages, error texts, the three starters, the guard of a preview | [part-1.md](part-1.md#templatests-what-a-mail-is-made-of) |
| `words.ts` | the texts for refused saves, tests that don't start and failed mails, a first guess for the mails of a day | [part-1.md](part-1.md#wordsts-what-the-codes-of-the-server-mean) |
| `picture.ts` | turns any picture into a small PNG in base64 | [part-1.md](part-1.md#picturets-a-small-png-from-any-picture) |
| `mail.module.css`, `mail-view.module.css` | styles of the first screen and of a drawn mail | [part-1.md](part-1.md#mailmodulecss-and-mail-viewmodulecss-the-styles) |
| `[templateId]/page.tsx` | server page of the editor | [part-2.md](part-2.md#pagetsx-the-server-page-of-the-editor) |
| `[templateId]/open-editor.tsx` | fetches what the editor needs, the choice of a start for a new template | [part-2.md](part-2.md#open-editortsx-what-comes-before-the-editor) |
| `[templateId]/draft.ts` | the draft, everything that changes it, and its steps back | [part-2.md](part-2.md#draftts-the-draft-and-what-changes-it) |
| `[templateId]/editor.tsx` | the editor: the bar, the mail, keys, save, test, the way out | [part-2.md](part-2.md#editortsx-the-editor) |
| `[templateId]/mail-text.tsx` | a text that is typed right in the mail, with its parameters as pieces | [part-2.md](part-2.md#mail-texttsx-a-text-typed-in-the-mail) |
| `[templateId]/use-carry.ts` | dragging a part to its place | [part-2.md](part-2.md#use-carryts-dragging-a-part) |
| `[templateId]/inspector.tsx` | the components of the picked part | [part-2.md](part-2.md#inspectortsx-the-components-of-a-part) |
| `[templateId]/drawers.tsx` | layers, parameters and the settings of a template | [part-2.md](part-2.md#drawerstsx-layers-parameters-and-settings) |
| `[templateId]/icons.tsx` | the icons of the editor | [part-2.md](part-2.md#iconstsx-the-icons) |
| `[templateId]/editor.module.css` | styles of the editor | [part-2.md](part-2.md#editormodulecss-the-styles-of-the-editor) |

The first screen also uses the shared `../game.module.css` (imported as `styles`). The folder has no test files.

Source folder: [mail/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.md). Turkish: [README.md](../../tr/frontend-dashboard-game-mail/README.md).

## Key concepts

- **One design, many languages.** Every text of a template is a map from a language to its words. Colors, fonts, places, pictures and QR codes are the same in all of them.
- **The template decides about a missing language.** Code asks for a language, and a template that lacks it goes out in its first one or not at all.
- **The server writes the HTML.** The panel sends parts and parameters. What a player gets, and what the eye of the editor shows, is written by the same code on the server. The mail one types into is drawn by the panel with the same numbers, the same fonts and the same shapes of QR codes.
- **The words of a mail with a code are fixed.** The editor moves and colors them, gives them a font, and adds pictures, lines and spaces. It can't change, copy or remove them, and no QR code stands beside them.
- **A picture travels in the mail or lies elsewhere.** One that is picked goes along in every mail and is there at once. One from a URL is loaded by the mail app of the player. Its address can come from the code of the game.
- **A draft has steps.** Every change is a function from one draft to the next, so undo and redo work for everything, also for typing.
- **A test is two requests.** The first puts a mail in line and gives a number, the page then asks for that number until the mail is sent or refused.
- **Codes of the server become words.** `templateErrors` and the stages in `words.ts` say what went wrong and what to do.
- **Limits here are only for comfort.** The server checks every field again.

## Reading order

1. This README, then "How it works" in [part-1.md](part-1.md#how-it-works-from-start-to-finish).
2. `templates.ts`: the types, everything else is about them.
3. `mail-templates.tsx`, `mail-view.tsx` with `fonts.ts` and `qr-picture.tsx`, `words.ts`, `picture.ts`.
4. [part-2.md](part-2.md): `draft.ts` first, then `editor.tsx` and its pieces.
5. ARCHITECTURE.md for flows, failures and "how to change" recipes.
