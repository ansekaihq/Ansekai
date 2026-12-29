# Architecture: dashboard game Mail page

Folder: `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`. Details per function: [part-1](../../../../../../../guide/en/frontend-dashboard-game-mail/part-1.md) (list of mails, what a mail is made of) and [part-2](../../../../../../../guide/en/frontend-dashboard-game-mail/part-2.md) (editor). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-mail/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: **template** = a mail made of parts with parameters, code sends it by its name. **row** = up to three parts beside each other. **components** = the settings of one part, beside it in the editor. **first language** = the one that has all texts and stands in for the others. **mail with a code** = forgotten password, proving an email, new email: words of the server, look of the game. **draft** = what the editor holds. **address** = a mail account the owner connected in the settings, or a name the game got from Ansekai there (`kind` is `ready`). **tester** = somebody who said yes to test mails of this developer. **stage** = the step at which a mail stopped.

## What it is

The Mail page of a game in the Ansekai panel. The owner sees all mails of the game, designs templates in many languages and gives the mails with codes their look. It is a thin client over the routes in `Ansekai/backend/src/game_mail/routes.cpp`: the server checks everything, keeps everything, writes the HTML and sends the mails. The accounts the mails go out through are in the [settings](../settings/ARCHITECTURE.md) of the game.

## Parts and how they talk

```
page.tsx (server) --> getGame, redirect if missing
   '-- MailTemplates (client) --> MailNote --> link to ../settings?tab=mail
            |-- cards --> mail-view.tsx (SmallMail), templates.ts (types, words)
            '-- ConfirmDialog
[templateId]/page.tsx (server) --> getGame, redirect if missing
   '-- OpenEditor (client) --> starters of templates.ts, SmallMail, askReady of ../settings/ready.ts
            '-- Editor --> draft.ts (useDraft and all changes)
                  |-- MailText (typing)   |-- use-carry.ts (dragging)
                  |-- Inspector (components of a part) --> ColorPicker, Select (fonts), qr-picture.tsx (shapes), picture of picture.ts
                  |-- Layers, Parameters, Settings (drawers.tsx)
                  |-- PickTester of ../settings/pick-tester.tsx
                  '-- mail-view.tsx (PartView), templates.ts (framed), words.ts (stageText, testErrors)
mail-view.tsx --> fonts.ts (stackOf), qr-picture.tsx (QrPicture) --> library uqr
../settings/mail-accounts.tsx, ready-address.tsx --> words.ts ; the type Account is used here
../kumi-area.tsx --> languageName and the type Listed
```

Server components pass only ids. Client components call `/api/game/mail...`, `rewrites()` in `frontend/next.config.ts` forwards to the backend. Only who may get a test from an address of Ansekai comes from `/api/mail/ready`, which the main answers itself. A game whose home is another server of the network is answered by that server, the main passes the call on, pictures too.

The mail is drawn twice: by `mail-view.tsx` as something to click and type into, and by `backend/src/game_mail/page.cpp` for the player. Both use the same numbers. The eye of the editor shows the second one.

Two more things exist on both sides. A QR code is an SVG of `qr-picture.tsx` in the panel and a PNG of `qr_picture.cpp` in the mail. The fonts of `fonts.ts` are the ones of `fonts()` in `page.cpp`, a mail keeps only their names.

## Main data flows

Open the page:

```
GET templates + GET mail, at the same time -> { reach, templates, codes, feet, fonts } + { accounts }
   accounts -> MailNote: no address | an own account stopped | none sends the codes | main one not tested | nothing
   templates, codes -> cards (six rows, first language), pictures from GET image
```

Design a mail:

```
typing, dragging, sliders, drawers -> change(draft => draft) -> a step in past -> the mail is drawn anew
the eye -> 150 ms -> POST preview {language, content} or {language, codes, content} -> {html} -> framed(html) -> <iframe sandbox="">
Save    -> POST template/save {templateId or "", name, content} -> the saved template, the address in the browser changes for a new one
        -> POST codes/save {kinds, content} for a mail with a code, one kind or all three
Send it to me -> save when something changed -> POST test {accountId, language, templateId or codes, to} -> {test: number}
        with an address from Ansekai and more than one tester the button is "Send a test" and asks for whom
        every 700 ms GET test?test=number -> waiting | sent | unsure | failed + stage + three digits
picture, logo of a QR code -> pictureOf(file): small PNG in base64 -> POST image -> id -> part.image
picture from a URL -> part.url, with parameters in it or one that is all of it -> loaded by the panel with the samples, by the mail app of the player with the values
QR code -> part.url -> an SVG in the panel, a PNG from the server for each player
```

A language that is missing, decided on the server when code sends:

```
ansekai.mail.send(player, { template, language, ... })
   no language          -> the first one of the template
   the same or a close one is there -> this one
   missing = "default"  -> the first one
   missing = "stop"     -> false, "no_language", and a warning in the logs when warn is on
```

## State and where it lives

- Real data: the backend database (templates with their versions, the looks of the mails with codes, pictures, the mails in line). Nothing is stored in the browser.
- Browser memory: `page` in `MailTemplates` is the last answer of the server. In the editor `useDraft` holds the draft with up to 100 steps back, `saved` is what the server has, and `dirty` compares the two. Texts of a language that was taken out stay in the draft only.
- What is being typed is in the page itself (`contenteditable`), `MailText` writes it into the draft with every letter.
- URL: `/mail/new` is an unsaved template, after the first save the path has its id. `/mail/reset`, `/mail/verify` and `/mail/change` are the mails with codes.

## Threads and locks

Single-threaded browser code. Previews of a draft are ended by an `AbortController` when a newer one starts, so an old answer never covers a new one. Load effects leave out answers that come after the page is gone. `pending` turns the buttons off while a save, a test or a picture runs. Two tabs that save the same template: the later save is the newest version.

## How it fails and recovers

- Missing game: both pages redirect to `/dashboard`.
- The list or the editor doesn't load (for example while the server of the game is being updated, `isOfToday` notices an older one): a text says so, loading the page again is the way back.
- A template a newer server saved: its card says that this server can't show it.
- An older server that sends no `fonts`: the editor works without fonts, QR codes, and addresses and heights of pictures (`today` is false).
- A picture from a URL that doesn't load: an icon stands in its place.
- Refused save: words for the code at the bottom of the editor, the draft stays as it is. A refused name opens the settings.
- A draft the server refuses while the eye is open: the words for it, the last good preview stays.
- Leaving with unsaved changes, by a link, by Back or by closing the tab: a question first.
- A test that fails says at which stage and what to do. The mail server's own text never comes to the panel, only its three digits.
- A test nobody hears of: after 180 questions the editor says that it is still on its way.
- An address from Ansekai that rests for a moment isn't a problem and gives no note, its card in the settings says why.
- The main doesn't say who the testers are: the test goes to the owner.

## Security boundaries

- Trusts: the backend. Every route takes only the signed in owner of the game, no deploy key and no program gets there.
- A test from an address of Ansekai goes to testers only. The dialog shows nobody else, and the main refuses everybody else.
- The panel writes no HTML of a mail and puts none into its own page. What the server wrote goes into a frame with `sandbox=""` and a Content Security Policy that allows no script and no request but pictures over `https`.
- What somebody types or pastes into a mail becomes text nodes, never HTML. Only the known pieces of parameters are elements.
- The words of the mails with codes are the ones of the server. A design without one of them, or with words nobody can read on their color, is refused there.
- Pictures leave the browser as a PNG that was drawn anew, and the server keeps only what is needed to see it. They come back as `image/png` to the owner only.
- A picture from a URL lies on the host that stands in the design, or on the one of the sample of its parameter. The server refuses a value with another host. `mail-view.tsx` asks for these pictures without a referrer.
- A QR code holds an `https` link or a code of letters and digits. No parameter a player types can stand in it, and the server checks it again with the values of every mail.
- A mail with a code has no QR code and no picture from a URL, so nothing in it leads anywhere.
- Checks here (letters, counts, contrast, ranges of the sliders) are for comfort. The server checks every field again.

## Performance limits

A test is asked for every 700 ms. The preview is only asked for while the eye is open, 150 ms after a change. A picture is at most 1000 pixels wide and 195,000 bytes before it leaves. A game has at most 50 templates, so the list has no pages, and a card carries six rows in one language. The components follow the picked part by setting two styles, not by rendering. The panel draws QR codes itself and asks the server for none, their squares are worked out again only when the text, the shapes or the logo change.

## Tests

No test file in this folder. The routes it calls are covered by `Ansekai/backend/tests/e2e/game_mail.py`, with the mail server of the tests in `mailserver.py`, those of an address from Ansekai by `ready_mail.py` beside it, the rules of templates by `Ansekai/backend/tests/game_mail_test.cpp`, and the QR codes and cut pictures of the server by `Ansekai/backend/tests/mail_pictures_test.cpp`.

## How to add / change

1. New code of the server: words in `saveErrors`, `readyErrors`, `testErrors` or `stages` (`words.ts`), or in `templateErrors` (`templates.ts`).
2. New type of part: `PartType`, `partNames`, `fresh` (`templates.ts`), `boxOf` (`mail-view.tsx`), its component (`inspector.tsx`), an icon, and the server (`template.hpp`, `kinds` in `template.cpp`, `cell` in `page.cpp`).
3. New look of a part: the field in `Part` and `fresh`, its input in `inspector.tsx`, `boxOf` or `placeOf`, and the same places on the server.
4. New kind of parameter: `ParameterKind`, `kindNames`, and the server with a rule for where its value may stand.
5. New language to offer: `languageCodes`, and `kFoot` in `page.cpp` for the last lines.
6. New starter: one entry in `starters`.
7. A number of how a mail is drawn: `mail-view.tsx` and `page.cpp` together, for a QR code `qr-picture.tsx` and `qr_picture.cpp`.
8. New font: the same entry in `fonts.ts` and in `fonts()` in `page.cpp`. New shape of a QR code: `qr-picture.tsx`, `inspector.tsx`, `qr.hpp` and `qr_picture.cpp`.
9. New change of a draft: a function in `draft.ts` that returns a new draft, called through `change`, with a `group` when it comes in small pieces.
10. Anything that shows HTML of a mail goes through `framed` into a frame with `sandbox=""`.
Keep `Suspense` around async server components. Add a CHANGELOG.md line under Unreleased for any change.
