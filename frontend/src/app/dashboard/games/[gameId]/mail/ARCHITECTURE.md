# Architecture: dashboard game Mail page

Folder: `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`. Details per function: [part-1](../../../../../../../guide/en/frontend-dashboard-game-mail/part-1.md) (addresses, list of templates, look of the codes) and [part-2](../../../../../../../guide/en/frontend-dashboard-game-mail/part-2.md) (designer). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-mail/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: **address** = a mail account the owner connected, the game sends from it. **main address** = the one that sends the codes of the players. **template** = a mail made of parts with parameters, code sends it by its name. **stage** = the step at which a mail stopped.

## What it is

The Mail page of a game in the Ansekai panel. The owner connects mail accounts, tests them, designs templates and gives the mails with codes a color and a logo. It is a thin client over the routes in `Ansekai/backend/src/game_mail/routes.cpp`: the server checks everything, keeps everything, writes the HTML and sends the mails.

## Parts and how they talk

```
page.tsx (server) --> getGame, redirect if missing
   |-- MailAccounts (client) --> Row, <dialog>, ConfirmDialog
   |        '-- words.ts: saveErrors, stageText, guessPerDay
   '-- MailTemplates (client) --> list, ConfirmDialog
            '-- MailLook (client) --> picture.ts, templates.ts (framed)
[templateId]/page.tsx (server) --> getGame, redirect if missing
   '-- Designer (client) --> templates.ts (types, starters, words, framed), picture.ts, words.ts
../kumi-area.tsx --> types Account and Listed (types only)
```

Server components pass only ids. Client components call `/api/game/mail...`, `rewrites()` in `frontend/next.config.ts` forwards to the backend. A game whose home is another server of the network is answered by that server, the main passes the call on.

## Main data flows

Connect and test an address:

```
dialog -> POST save {accountId or "", address, senderName, host, port, username, password, perDay}
   ok      -> the whole page comes back -> setPage
   refused -> saveErrors[code]
"Send a test" -> POST test {accountId, language} -> {test: number}
   every 700 ms GET test?test=number -> waiting | sent | unsure | failed + stage + three digits
   done -> show it on the row, GET the page again
```

Design a template:

```
typing -> draft -> 350 ms -> POST preview {content} -> {subject, html} -> framed(html) -> <iframe sandbox="">
Save   -> POST template/save {templateId or "", name, content} -> the saved template, the address in the browser changes for a new one
Send it to me -> save -> POST test {accountId, templateId, language} -> asked for like above
picture -> pictureOf(file): small PNG in base64 -> POST image -> id -> part.image
```

Look of the mails with codes: a color and the id of a picture, preview 300 ms after a change through the same route with `look` in place of `content`, saved with `POST look`.

## State and where it lives

- Real data: the backend database (accounts, templates with their versions, pictures, the look, the mails in line). Nothing is stored in the browser.
- Browser memory: `page` in `MailAccounts` and `MailTemplates` is the last answer of the server. `form` is the open dialog. `draft` in `Designer` is what is being typed, `saved` is what the server has.
- The password is only in `form`, from typing it until the dialog closes. No answer of the server has one.
- URL: `/mail/new` is an unsaved template, after the first save the path has its id.

## Threads and locks

Single-threaded browser code. Previews of a draft are ended by an `AbortController` when a newer one starts, so an old answer never covers a new one. Load effects leave out answers that come after the page is gone. `pending` turns the buttons off while a save or a test runs. Two tabs that save the same template: the later save is the newest version.

## How it fails and recovers

- Missing game: both pages redirect to `/dashboard`.
- The list doesn't load (for example while the server of the game is being updated): a text says so, loading the page again is the way back.
- Refused save: words for the code, the form or the draft stays as it was typed.
- A test that fails says at which stage and what to do. The mail server's own text never comes to the panel, only its three digits.
- A test nobody hears of: after 290 questions the row says that it took too long, in the designer after 180 that it is still on its way.
- A draft the server refuses: the words stand above the frame, the last good preview stays.
- A template that is gone: a text in place of the designer.

## Security boundaries

- Trusts: the backend. Every route takes only the signed in owner of the game, no deploy key and no program gets there.
- The password goes to the server once and is kept locked there for one server, port and user name. A change of any of these asks for it again.
- The panel writes no HTML of a mail and puts none into its own page. What the server wrote goes into a frame with `sandbox=""` and a Content Security Policy that allows no script and no request.
- Pictures leave the browser as a PNG that was drawn anew, and the server keeps only what is needed to see it.
- Checks here (`maxLength`, the counts of parts and parameters, the three ports) are for comfort. The server checks every field again.
- Texts in an address or a template are shown by React and escaped.

## Performance limits

A test is asked for every 700 ms. Previews wait 300 ms (look) and 350 ms (designer) without a change. A picture is at most 1000 pixels wide and 195,000 bytes before it leaves, a logo 480 pixels wide. A game has at most 50 templates, so the list has no pages.

## Tests

No test file in this folder. The routes it calls are covered by `Ansekai/backend/tests/e2e/game_mail.py`, with the mail server of the tests in `mailserver.py`, and the rules of templates by `Ansekai/backend/tests/game_mail_test.cpp`.

## How to add / change

1. New code of the server: words in `saveErrors` or `stages` (`words.ts`), or in `templateErrors` (`templates.ts`).
2. New field of an address: `Account`, `Form`, `empty`, an input in the dialog, `save` in `routes.cpp`; also `moved` when the password must be typed again for it.
3. New type of part: `PartType`, `partNames`, its fields in `designer.tsx`, and the server (`template.hpp`, `template.cpp`).
4. New kind of parameter: `ParameterKind`, `kindNames`, and the server with a rule for where its value may stand.
5. New starter: one entry in `starters`.
6. Anything that shows HTML of a mail goes through `framed` into a frame with `sandbox=""`.
Keep `Suspense` around async server components. Add a CHANGELOG.md line under Unreleased for any change.
