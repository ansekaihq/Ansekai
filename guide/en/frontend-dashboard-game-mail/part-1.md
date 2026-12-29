# frontend-dashboard-game-mail, part 1: the list of mails and what a mail is made of

## What this part is

Ansekai is a game backend with a web panel. This part is the first screen of the Mail page of a game, `/dashboard/games/<gameId>/mail`, and the files both screens share. They are in `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`.

The screen has up to three groups:

1. **A note**, only when no mail can go out: the game has no address, one stopped, none sends the codes, or the main one isn't tested. It leads to the settings of the game.
2. **Your templates**: the mails the code of the game can send, each with a name, as small pictures. The editor behind them is in [part 2](part-2.md).
3. **Mails with codes**: the mails for a forgotten password, for proving an email and for a new email. They go out by themselves when a player asks for a code. Their words are the ones of the server, their look is designed in the same editor.

Mails go out through an account of the owner, or from an address the game got from Ansekai. Both are on the Mail tab of the settings, see [part 2 of the settings](../frontend-dashboard-game-settings/part-2.md).

## How it works from start to finish

```
/dashboard/games/G/mail                    (page.tsx, server component)
   getGame(G)  -> not found? redirect /dashboard
   '-- MailTemplates  (client)
         GET  /api/game/mail/templates?id=G  -> { reach, templates, codes, feet, fonts }
         GET  /api/game/mail?id=G            -> { accounts, most, testTo, ready }, for the note
         MailNote      -> link to /dashboard/games/G/settings?tab=mail
         a card        -> SmallMail, link to /mail/<id of the template> or /mail/<kind of the code>
         its pictures  -> GET /api/game/mail/image?id=G&image=I
         New template  -> link to /mail/new
         Delete        -> POST /api/game/mail/template/delete -> the list as it is now
```

From an empty page to a mail that arrives:

1. The note says that no address is connected and leads to the settings. The owner takes one from Ansekai there, or connects a mail account and sends a test.
2. "New template" opens the editor with a choice of three starts. The template can be made before any address is connected.
3. Code sends it by its name: `ansekai.mail.send(player, { template = "gift-code", language = "tr", params = { player = "Mia", code = "ABCD-1234" } })`. In Kumi it is the node Send mail.
4. The mails with codes need no code at all, the players ask for them.

## Files

### `page.tsx`: the server page of Mail

#### `metadata`
Title "Mail · Ansekai".

#### `Mail({ params })` (private async server component)
Awaits `params` for the `gameId` and calls `getGame`. Without a game it redirects to `/dashboard`. Then it renders the title, the subtitle `Mails <game name> sends to its players.` and `MailTemplates`. Mail has no settings gear, because no game client calls it as a module.

#### `MailPage({ params })` (default export)
Wraps `Mail` in `<Suspense fallback={null}>`.

### `mail-templates.tsx`: the templates and the mails with codes

A client component. It holds the note, the cards and the question before a template is deleted.

#### `type Page` (private)
A `TemplatesPage` with the `accounts` of the game.

#### `MailTemplates({ gameId })`
State: `page` (null until loaded), `missing` (it didn't load), `removing` (the template in the question), `pending`, `error`.

- Load effect: asks for the templates and for the accounts at the same time. When one of them is refused, or the answer is the one of an older server (`isOfToday`), `missing` is set and a text says so. An answer that comes after the page is gone is left out (`here`).
- `remove(template)`: POSTs `/api/game/mail/template/delete`, the answer is the list as it is now. Errors go through `templateErrors`.

What it renders:

- An empty box while it loads, and `MailNote` on top.
- "Your templates": a line that says that only players with a proven email get them, and how many these are when some didn't prove theirs yet (`reach.verified` of `reach.players`). When the game sends from an address of Ansekai, only an email proven with a code from Ansekai counts. Then a card for each template with a small picture in its first language, its name, its subject with the samples, up to three of its languages with the number of the others, and how many players turned it off. The button in the corner deletes it after a question. The last card is "New template".
- "Mails with codes": a line that says that these also go to an email nobody proved yet, and a card for each of the three kinds, with the English words and the two languages they have.

A template this server can't read has a text in place of its picture. That happens when a newer server saved it.

#### `MailNote({ accounts, settings })` (private)
Why no mail goes out right now. It shows the first of these and nothing when none is true:

| What is true | What it says | Its link |
|---|---|---|
| the game has no address | "No address is connected yet" | "Get an address" |
| a tested account of the owner rests after an error | `<address> stopped`, where it stopped (`stageText`) and how many mails wait | "Open the settings" |
| no address is the main one | "No address sends the codes yet". This happens with an address from Ansekai alone on a plan without mails a day, like Solo: it only sends tests there | "Open the settings" |
| the main account isn't tested | `<address> isn't tested yet` | "Send a test" |

All links lead to the Mail tab of the settings. An address from Ansekai that rests is left out: it does that for a moment all the time, and its card in the settings says when something is wrong.

### `mail-view.tsx`: a mail drawn in the panel

The editor needs a mail one can click and type into, the list needs small pictures of it. So this file, a client module, draws the parts with React, with the same numbers as `backend/src/game_mail/page.cpp`. What a player gets is always the mail of the server, the editor can show that one too.

#### `pictureUrl(gameId, image)`
The address of a picture of the game: `/api/game/mail/image?id=...&image=...`. Only the signed in owner gets it.

#### `logical(align)` (private), `placeOf(part)`, `boxOf(part)`
Styles of a part. `placeOf` is the space around it and where it stands in its place. `boxOf` is the part itself: the size, color and font of its letters, its fill, its corners. A button and a code box are as wide as their words, or as wide as their place with `wide`. A code box without a font of its own has `mono`. A picture with a `height` fills this shape with its middle (`object-fit: cover`). `logical` turns left and right into the start and the end of a line, so a mail in Arabic or Hebrew is mirrored.

#### `PartView({ part, gameId, parameters, children })`
One part with `children` in place of its words: plain text in the list, a text one can type into in the editor. `parameters` are for what stands in `url`, their samples go into it:

- A QR code is drawn by `QrPicture`. While it holds nothing it shows an example and is pale (`data-unset`).
- A picture comes from the game (`pictureUrl`), or from its `url` when that is an `https` address with the samples in it.

#### `Picture({ source, style })` (private)
The `<img>` of a picture. Without an address, or when it doesn't load, an icon stands in an empty box. The request carries no referrer. Until the picture is there, its place is at least 90 points high.

#### `withSamples(text, parameters)`
Puts the samples of the parameters into a text, an address or what a QR code holds. A `{name}` that is no parameter stays as it is.

#### `SmallMail({ gameId, design, language, parameters, words })`
A whole mail at 36 % of its size, cut off below. Nothing in it can be clicked and screen readers skip it. `words` are the ones of a mail with a code, they stand where a part has a `role`. Also used for the starts of a new template.

### `fonts.ts`: the fonts of a mail

#### `fonts`, `type Font`, `stackOf(font)`
Mail apps load no fonts, so a mail can only use the ones a phone or a computer has already. `fonts` has twelve of them by name: `system`, `arial`, `verdana`, `trebuchet`, `rounded`, `georgia`, `times`, `palatino`, `impact`, `comic`, `courier` and `mono`. Each has a `label` for the page and a `stack`: the font, and behind it the nearest ones for the systems that don't have it.

A mail keeps only the name. The server has the same list in `fonts()` in `page.cpp` and refuses every other name with `invalid_font`. `stackOf` gives the stack of a name, and the one of `system` when there is none.

### `qr-picture.tsx`: a QR code drawn in the panel

A mail runs nothing and most mail apps draw no SVG, so the server draws a QR code as a PNG (`backend/src/game_mail/qr_picture.cpp`). This file draws the same one as an SVG, with the same numbers. So it follows every change in the editor at once, without a request.

#### `type QrDots`, `type QrEyes`, `quiet`, `hole`, `mostText`
`QrDots` are the shapes of the squares: `square`, `soft` (a little round), `round` and `smooth` (they flow into each other). `QrEyes` are the shapes of the three large corners a camera looks for: `square`, `soft`, `round` and `drop` (it points to the middle). `quiet` are the 4 empty squares around the code. `hole` is the place of a logo, 22 % of a side and at least 5 squares. `mostText` is 200 bytes, a longer text is cut off here and refused by the server.

#### `Corners`, `box`, `all` (private), `eyePath(shape, x, y, right, below)`, `dotsPath(shape, side, dark, from)`
They write the paths of the SVG. `eyePath` is one of the three corners, a ring of seven squares with a box of three in it. `dotsPath` are all dark squares. The editor draws its buttons for the shapes with these two as well.

#### `QrPicture({ holds, dots, eyes, ink, accent, fill, logo })`
The whole code. `encode` of the library `uqr` says which squares are dark. Without a logo a code can still be read when 15 % of it is lost, with one it is a stronger code that can lose 30 %. The squares below the logo stay empty. The logo has round corners, with `square` squares it has sharp ones. An empty text shows the code of `https://yourgame.com`. The squares are worked out again only when the text, the shapes or the logo change (`useMemo`).

### `templates.ts`: what a mail is made of

A plain module without React, used by both screens and by Kumi.

#### `type Part` and its small types
`PartType` is `heading`, `text`, `button`, `code`, `image`, `qr`, `line` or `space`. `Texts` is one text for each language, like `{ en: "Hi", tr: "Selam" }`. A part has the fields its type has, the server refuses any other one:

| Field | Which types | Meaning | Values |
|---|---|---|---|
| `text` | heading, text, button, code, image | its words, of a picture what it shows | `Texts` |
| `role` | heading, text and code of a mail with a code | which words of the server stand here | `what`, `code`, `life`, `not_you`, `game` |
| `url` | button, image, qr | where a button leads, where a picture lies that isn't in the mail, what a QR code holds | an `https` address, in a QR code also a code like `ABCD-1234` |
| `image` | image, qr | the id of a picture, of a QR code the logo in its middle | |
| `align` | all but line and space | where it stands in its place | `left`, `center`, `right` |
| `font` | heading, text, button, code | the font of its letters, without one it is the one of the mail, in a code box `mono` | a name of `fonts` |
| `ink` | heading, text, button, code, qr | color of the letters or of the squares | `#rrggbb` |
| `fill` | button, code, line, qr | color of the box or the line, or behind the QR code | `#rrggbb` |
| `dots` | qr | the shape of its squares | `square`, `soft`, `round`, `smooth` |
| `eyes` | qr | the shape of its three corners | `square`, `soft`, `round`, `drop` |
| `accent` | qr | color of its three corners | `#rrggbb` |
| `size` | heading, text, button, code | size of the letters | 11 to 44 |
| `corners` | button, code, image, qr | how round it is | 0 to 40 |
| `above`, `below` | all but space | space around it | 0 to 80 |
| `height` | line, space, image | how thick or how high, a picture without one has the height of its shape | 1 to 12, 4 to 120, up to 600 |
| `width` | image, qr | percent of its place | 10 to 100, 20 to 100 |
| `wide` | button, code | over its whole place | true or false |

A picture has either `image` or `url`. In a mail with a code it has `image`.

#### `Parameter`, `Design`, `Content`, `Template`, `Listed`
- `ParameterKind`: `text` (the code wrote it), `player` (a player typed it), `link` (the end of an address), `picture` (the whole address of a picture, from the same host as its `sample`). `Parameter` is `{ name, kind, sample, most }`: `sample` stands in the preview, `most` is how many letters the value can have.
- `Design` is what a mail looks like: `background`, `card` (the color behind the parts), `font` (none is `system`) and `rows`, each with up to three parts.
- `Content` is a whole template: a `Design` with `subject` (`Texts`), `languages`, `language` (the first one), `missing` (`default` sends the first language when code asks for one that isn't there, `stop` sends nothing), `warn` (the logs say so then) and `parameters`.
- `Template` is `{ id, name, version, content }`.
- `Listed` is a row of the list. `parameters` and `languages` are lists of names. `card` is a `Content` with the first six rows in the first language, or null when the server can't read the template.

#### `CodeKind`, `CodeWords`, `CodeMail`, `Foot`, `TemplatesPage`
- `CodeKind` is `reset`, `verify` or `change`. `CodeWords` has the words of one language by their role, and the subject. `CodeMail` is `{ kind, content, words }`: the `Design` a game gave it and the words in English and Turkish.
- `Foot` is what the server writes below the mail of a template: `why` it came and the two links to get no more (`kind`, `address`).
- `TemplatesPage` is the answer of `GET /api/game/mail/templates`: `templates`, `codes`, `feet` (a `Foot` by language), `reach` and `fonts`, the names of the fonts the server knows. A server of an older version sends no `fonts`. It knows no QR codes and no addresses and heights of pictures either, so the editor doesn't offer any of these there.

#### `isOfToday(page)`
Tells whether the answer has `codes` and `feet`. The servers of a network get an update one after the other, so for some minutes one of them may answer like an older version. Both screens then say that the server is being updated.

#### `codeNames`, `isCodeKind(id)`
What the three mails with codes are called on the page ("Password reset", "Email check", "New email"), and whether the last piece of the address is one of them.

#### `guard` (private) and `framed(html)`
`framed` puts a Content Security Policy into the head of the HTML before the frame gets it: no scripts, its own styles, and no requests except for pictures over `https`. Links open nowhere, because the frame is `sandbox=""`. The server made the HTML from checked parts already, the frame is a second lock.

#### `partNames`, `kindNames`, `hasWords(type)`, `mostLetters`
What the parts and the kinds of parameters are called on the page, for example `code` is "Code box" and `player` is "Typed by a player". `hasWords` is true for heading, text, button and code box. `mostLetters` is how long the text of each type can be.

#### `fresh` (private) and `newPart(type, more)`
How a part looks when it is new. These are the same numbers the server takes for a field that is missing. `newPart` makes such a part, `more` goes over it.

#### `languageCodes`, `languageName(code)`, `isRightToLeft(language)`
The 31 languages the editor offers. The server takes any other code of the same form too. `languageName` is the name of a language in itself, like "Deutsch" for `de`. `isRightToLeft` is true for Arabic, Hebrew, Persian and Urdu.

#### `templateErrors`
The words for the codes of the template routes, from `invalid_name` and `name_taken` to `invalid_qr`, `hard_to_scan`, `hard_to_read`, `words_too_far` and `mail_too_large`. The editor and the list use the same ones.

#### `player`, `base`, `say` (private) and `starters`
Three templates to start from: `gift` (name `gift-code`, with the parameters `player` and `code`), `ban` (name `account-notice`, with `player`, `reason` and `until`) and `empty`. They are in English. The private helpers are the parameter they share, the colors and languages they share, and a short way to write a row with one part.

### `words.ts`: what the codes of the server mean

The mail server's own text never comes to the panel. The server sends the name of the step and the three digits of the answer, and this file turns them into something an owner can act on. The settings use it for the addresses, this page for its note and the editor for a test.

#### `saveErrors`
The words for a refused save of an address: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `password_needed`, `address_taken`, `address_of_site`, `too_many_accounts`, `account_not_found`, `no_key_file`, `too_many_requests`, `region_updating`.

#### `readyErrors`
The same for an address from Ansekai: the name (`invalid_name`, `name_reserved`, `name_taken`, `sender_name_closed`), the answers (`invalid_reply_to`, `reply_to_unknown`), the testers (`own_address`, `invalid_address`, `too_many_testers`, `too_many_invites`, `invited_today`, `tester_refuses`, `mail_off`), more mails (`invalid_wanted`, `invalid_purpose`), and `only_tests`, `ready_off`, `main_away`, `too_many_requests`.

#### `testErrors`
Why a test didn't even start: `too_many_requests`, `test_waits`, `over_limit` (the use of the month reached the limit, and a test from an address of Ansekai costs like every mail) and `invalid_address`. The settings and the editor use it.

#### `stages` (private) and `stageText(stage, code)`
`stages` has a sentence for every step a mail can stop at:

| Stage | Where it stopped |
|---|---|
| `connect` | the mail server didn't answer |
| `blocked` | the name leads to a private address |
| `secure` | no encrypted connection |
| `certificate` | the certificate belongs to another server name |
| `login`, `no_login` | the login was refused, or the server offers none we know (PLAIN or LOGIN) |
| `sender`, `recipient` | the sender or the recipient was refused |
| `data`, `text` | the server takes no mails now, or refused this one |
| `day_is_full` | the provider says it is enough for today |
| `unsure` | the server took the mail and never answered |
| `password` | the saved password can't be opened any more, it has to be typed again |
| `written` | the mail couldn't be put together |
| `late` | it took too long |

More words come from the main, for an address from Ansekai:

| Stage | Why it didn't go |
|---|---|
| `no_tester`, `tester_full`, `tests_full` | the test went to nobody who said yes, or the tests of a day are used up |
| `day_full`, `total_full` | the mails of a day are used up, of this account or of all together |
| `stopped`, `plan`, `no_address`, `off`, `game_stopped` | the address is stopped, the plan only sends tests, the game has no such address any more, the admin turned them off, the game itself is stopped |
| `bounced`, `returned`, `complained`, `not_verified`, `too_many` | the mailbox doesn't exist, the last mail to it came back, its owner called a mail spam, nobody proved it, it got too many codes |
| `mail_too_large` | the mail is too large |
| `no_answer` | it was sent and nobody confirmed it |
| `main_away`, `amazon_away`, `our_trouble`, `unchecked`, `held`, `pace` | it waits for something on the side of the server and goes on by itself |

`stageText` returns the sentence, with "It said 535." behind it when there are three digits. A stage without a sentence gives "The mail didn't go out."

#### `guessPerDay(host)`
What the plain accounts of a few providers take in a day: 500 for `smtp.gmail.com`, 300 for names that end with `brevo.com` or `sendinblue.com`, 100 for `resend.com`, null for all others. It only fills an empty field, the owner can type another number.

### `picture.ts`: a small PNG from any picture

#### `mostBytes`, `widest`
195,000 bytes and 1000 pixels. The server takes 200 KB for a picture.

#### `pictureOf(file, most = widest)`
Reads the file with `createImageBitmap`, draws it on a canvas and makes a PNG. While that is too large, or higher than 1200 pixels, it tries again with 80 % of the width, 12 times at most and not below 16 pixels. Returns the bytes in base64. Throws when the file is no picture or doesn't get small enough. Every mail carries the pictures that are picked, so they have to be small. The logo of a QR code comes through here too.

### `mail.module.css` and `mail-view.module.css`: the styles

`mail.module.css` is the first screen, imported as `own`: the empty box while it loads (`loading`), the note (`note`, `data-stopped` makes it orange), the groups (`group`) and the cards (`cards`, `card`, `fresh`, `unread`, `tags`, `off`, `drop`). The delete button of a card shows when the pointer is over it, when a key reaches it, and always on a touch screen. At `40rem` the link of the note goes below its text.

`mail-view.module.css` is a drawn mail, used by both screens: `mail` is the card of 560 points with the letters of a mail app, `row` and `part` put up to three parts beside each other with 14 points between them, `picture` and `noPicture` are for pictures, `data-unset` makes a QR code pale that holds nothing yet, `small` is the small picture of the list.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| a mail | 560 points wide, 32 inside on each side, 14 between two parts | the same numbers as in `page.cpp` |
| `card` of a template | the first 6 rows | `kCardRows` on the server |
| `languageCodes` | 31 | what the editor offers |
| languages of a template | at most 20 | `too_many_languages`, the server checks it |
| templates of a game | at most 50 | the server checks it, so the list has no pages |
| `mostLetters` | heading 150, text 5000, button 60, code box 100, picture 150 | letters of a text in each language |
| `mostBytes` / `widest` | 195,000 bytes / 1000 pixels | `pictureOf` |
| pictures of a game | at most 100 | the server checks it |
| `fonts` | 12 | the same list as `fonts()` in `page.cpp` |
| `quiet` / `hole` | 4 squares / 22 % of a side | the empty edge of a QR code, and the place of its logo |
| `mostText` | 200 bytes | what a QR code holds, `kMaxQrText` on the server |

## Things that bite

- `mail-view.tsx` and `page.cpp` hold the same numbers. So do `fresh` and the list of kinds in `template.cpp`, `fonts.ts` and `fonts()` in `page.cpp`, and `qr-picture.tsx` and `qr_picture.cpp`. Change both sides, or the editor shows another mail than the player gets.
- A font shows up only when the device has it. The mail looks different on a phone without it, the next font of the stack stands there.
- The panel loads a picture from a URL itself, in the list and in the editor, with the samples in its address.
- The list needs both answers. A server that gives the templates and not the accounts shows the text for `missing`.
- `MailNote` shows one thing at a time. A game with two problems shows the second one after the first is solved.
- A resting account of the owner says "stopped" also when others work. Its mails wait, they aren't lost.
- `card` has no more than six rows and one language. Never save it as a template, ask `GET template` for the whole one.
- `isCodeKind` decides which screen an address opens, so a template never gets one of these three words as its id. Its name can be one of them.
- After a delete, code that sends the template gets `unknown_template`, and mails that wait with it don't go out.
- Keep `framed` around every HTML that goes into a frame, and keep `sandbox=""` on the frame.

## How to change it

1. **Add a word for a new code of the server.** A refused save of an address goes into `saveErrors` (of one from Ansekai into `readyErrors`), a step a mail can stop at into `stages` in `words.ts`, a code of a template route into `templateErrors` in `templates.ts`. A code without words gets a general text.
2. **Add a starter.** One entry in `starters` with a name the server takes: small letters, digits and dashes. Every parameter in its texts has to be in `parameters`.
3. **Offer another language.** One code in `languageCodes`. The name comes from the browser. For the last lines of the server add it to `kFoot` in `backend/src/game_mail/page.cpp`, without that they are in English. Is it written from right to left, add it to `isRightToLeft` and to the same list in `page.cpp`.
4. **Change how a part is drawn.** `boxOf` and `placeOf` here, and `cell`, `picture` and `cell_html` in `page.cpp`. For a QR code `qr-picture.tsx` here and `qr_picture.cpp` there.
5. **Add a font.** One entry in `fonts`, and one with the same name and the same fonts in `fonts()` in `page.cpp`.
6. **Add a guess for a provider.** One line in `guessPerDay`.
7. After any change add a line under Unreleased in `CHANGELOG.md`.
