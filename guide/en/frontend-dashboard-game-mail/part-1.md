# frontend-dashboard-game-mail, part 1: the list of mails and what a mail is made of

## What this part is

Ansekai is a game backend with a web panel. This part is the first screen of the Mail page of a game, `/dashboard/games/<gameId>/mail`, and the files both screens share. They are in `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`.

The screen has up to three groups:

1. **A note**, only when no mail can go out: no address is connected, an address stopped, or the main one isn't tested. It leads to the settings of the game.
2. **Your templates**: the mails the code of the game can send, each with a name, as small pictures. The editor behind them is in [part 2](part-2.md).
3. **Mails with codes**: the mails for a forgotten password, for proving an email and for a new email. They go out by themselves when a player asks for a code. Their words are the ones of the server, their look is designed in the same editor.

Mails go out through the account of the owner. Ansekai sends none of them through its own mail server. The accounts are on the Mail tab of the settings, see [part 2 of the settings](../frontend-dashboard-game-settings/part-2.md).

## How it works from start to finish

```
/dashboard/games/G/mail                    (page.tsx, server component)
   getGame(G)  -> not found? redirect /dashboard
   '-- MailTemplates  (client)
         GET  /api/game/mail/templates?id=G  -> { reach, templates, codes, feet }
         GET  /api/game/mail?id=G            -> { accounts, most, testTo }, for the note
         MailNote      -> link to /dashboard/games/G/settings?tab=mail
         a card        -> SmallMail, link to /mail/<id of the template> or /mail/<kind of the code>
         its pictures  -> GET /api/game/mail/image?id=G&image=I
         New template  -> link to /mail/new
         Delete        -> POST /api/game/mail/template/delete -> the list as it is now
```

From an empty page to a mail that arrives:

1. The note says that no address is connected and leads to the settings. The owner connects one there and sends a test.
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
- "Your templates": a line that says how many players can get them, when some didn't prove their email yet (`reach.verified` of `reach.players`). Then a card for each template with a small picture in its first language, its name, its subject with the samples, up to three of its languages with the number of the others, and how many players turned it off. The button in the corner deletes it after a question. The last card is "New template".
- "Mails with codes": a card for each of the three kinds, with the English words and the two languages they have.

A template this server can't read has a text in place of its picture. That happens when a newer server saved it.

#### `MailNote({ accounts, settings })` (private)
Why no mail goes out right now. It shows the first of these and nothing when none is true:

| What is true | What it says | Its link |
|---|---|---|
| no account is connected | "No address is connected yet" | "Connect an address" |
| a tested account rests after an error | `<address> stopped`, where it stopped (`stageText`) and how many mails wait | "Open the settings" |
| the main account isn't tested | `<address> isn't tested yet` | "Send a test" |

All three links lead to the Mail tab of the settings.

### `mail-view.tsx`: a mail drawn in the panel

The editor needs a mail one can click and type into, the list needs small pictures of it. So this file draws the parts with React, with the same numbers as `backend/src/game_mail/page.cpp`. What a player gets is always the mail of the server, the editor can show that one too.

#### `pictureUrl(gameId, image)`
The address of a picture of the game: `/api/game/mail/image?id=...&image=...`. Only the signed in owner gets it.

#### `logical(align)` (private), `placeOf(part)`, `boxOf(part)`
Styles of a part. `placeOf` is the space around it and where it stands in its place. `boxOf` is the part itself: the size and color of its letters, its fill, its corners. A button and a code box are as wide as their words, or as wide as their place with `wide`. `logical` turns left and right into the start and the end of a line, so a mail in Arabic or Hebrew is mirrored.

#### `PartView({ part, gameId, children })`
One part with `children` in place of its words: plain text in the list, a text one can type into in the editor. A picture part without a picture shows an icon in an empty box.

#### `withSamples(text, parameters)`
Puts the samples of the parameters into a text. A `{name}` that is no parameter stays as it is.

#### `SmallMail({ gameId, design, language, parameters, words })`
A whole mail at 36 % of its size, cut off below. Nothing in it can be clicked and screen readers skip it. `words` are the ones of a mail with a code, they stand where a part has a `role`. Also used for the starts of a new template.

### `templates.ts`: what a mail is made of

A plain module without React, used by both screens and by Kumi.

#### `type Part` and its small types
`PartType` is `heading`, `text`, `button`, `code`, `image`, `line` or `space`. `Texts` is one text for each language, like `{ en: "Hi", tr: "Selam" }`. A part has the fields its type has, the server refuses any other one:

| Field | Which types | Meaning | Values |
|---|---|---|---|
| `text` | heading, text, button, code, image | its words, of a picture what it shows | `Texts` |
| `role` | heading, text and code of a mail with a code | which words of the server stand here | `what`, `code`, `life`, `not_you`, `game` |
| `url` | button | where it leads | an `https` address |
| `image` | image | the id of a picture | |
| `align` | all but line and space | where it stands in its place | `left`, `center`, `right` |
| `ink` | heading, text, button, code | color of the letters | `#rrggbb` |
| `fill` | button, code, line | color of the box or the line | `#rrggbb` |
| `size` | heading, text, button, code | size of the letters | 11 to 44 |
| `corners` | button, code, image | how round it is | 0 to 40 |
| `above`, `below` | all but space | space around it | 0 to 80 |
| `height` | line, space | how thick or how high | 1 to 12, 4 to 120 |
| `width` | image | percent of its place | 10 to 100 |
| `wide` | button, code | over its whole place | true or false |

#### `Parameter`, `Design`, `Content`, `Template`, `Listed`
- `ParameterKind`: `text` (the code wrote it), `player` (a player typed it), `link` (the end of an address). `Parameter` is `{ name, kind, sample, most }`: `sample` stands in the preview, `most` is how many letters the value can have.
- `Design` is what a mail looks like: `background`, `card` (the color behind the parts) and `rows`, each with up to three parts.
- `Content` is a whole template: a `Design` with `subject` (`Texts`), `languages`, `language` (the first one), `missing` (`default` sends the first language when code asks for one that isn't there, `stop` sends nothing), `warn` (the logs say so then) and `parameters`.
- `Template` is `{ id, name, version, content }`.
- `Listed` is a row of the list. `parameters` and `languages` are lists of names. `card` is a `Content` with the first six rows in the first language, or null when the server can't read the template.

#### `CodeKind`, `CodeWords`, `CodeMail`, `Foot`, `TemplatesPage`
- `CodeKind` is `reset`, `verify` or `change`. `CodeWords` has the words of one language by their role, and the subject. `CodeMail` is `{ kind, content, words }`: the `Design` a game gave it and the words in English and Turkish.
- `Foot` is what the server writes below the mail of a template: `why` it came and the two links to get no more (`kind`, `address`).
- `TemplatesPage` is the answer of `GET /api/game/mail/templates`: `templates`, `codes`, `feet` (a `Foot` by language) and `reach`.

#### `isOfToday(page)`
Tells whether the answer has `codes` and `feet`. The servers of a network get an update one after the other, so for some minutes one of them may answer like an older version. Both screens then say that the server is being updated.

#### `codeNames`, `isCodeKind(id)`
What the three mails with codes are called on the page ("Password reset", "Email check", "New email"), and whether the last piece of the address is one of them.

#### `guard` (private) and `framed(html)`
`framed` puts a Content Security Policy into the head of the HTML before the frame gets it: no scripts, no requests, only pictures that are in the HTML and its own styles. Links open nowhere, because the frame is `sandbox=""`. The server made the HTML from checked parts already, the frame is a second lock.

#### `partNames`, `kindNames`, `hasWords(type)`, `mostLetters`
What the parts and the kinds of parameters are called on the page, for example `code` is "Code box" and `player` is "Typed by a player". `hasWords` is true for heading, text, button and code box. `mostLetters` is how long the text of each type can be.

#### `fresh` (private) and `newPart(type, more)`
How a part looks when it is new. These are the same numbers the server takes for a field that is missing. `newPart` makes such a part, `more` goes over it.

#### `languageCodes`, `languageName(code)`, `isRightToLeft(language)`
The 31 languages the editor offers. The server takes any other code of the same form too. `languageName` is the name of a language in itself, like "Deutsch" for `de`. `isRightToLeft` is true for Arabic, Hebrew, Persian and Urdu.

#### `templateErrors`
The words for the codes of the template routes, from `invalid_name` and `name_taken` to `hard_to_read`, `words_too_far` and `mail_too_large`. The editor and the list use the same ones.

#### `player`, `base`, `say` (private) and `starters`
Three templates to start from: `gift` (name `gift-code`, with the parameters `player` and `code`), `ban` (name `account-notice`, with `player`, `reason` and `until`) and `empty`. They are in English. The private helpers are the parameter they share, the colors and languages they share, and a short way to write a row with one part.

### `words.ts`: what the codes of the server mean

The mail server's own text never comes to the panel. The server sends the name of the step and the three digits of the answer, and this file turns them into something an owner can act on. The settings use it for the addresses, this page for its note and the editor for a test.

#### `saveErrors`
The words for a refused save of an address: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `password_needed`, `address_taken`, `address_of_site`, `too_many_accounts`, `account_not_found`, `no_key_file`, `too_many_requests`, `region_updating`.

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

`stageText` returns the sentence, with "It said 535." behind it when there are three digits. A stage without a sentence gives "The mail didn't go out."

#### `guessPerDay(host)`
What the plain accounts of a few providers take in a day: 500 for `smtp.gmail.com`, 300 for names that end with `brevo.com` or `sendinblue.com`, 100 for `resend.com`, null for all others. It only fills an empty field, the owner can type another number.

### `picture.ts`: a small PNG from any picture

#### `mostBytes`, `widest`
195,000 bytes and 1000 pixels. The server takes 200 KB for a picture.

#### `pictureOf(file, most = widest)`
Reads the file with `createImageBitmap`, draws it on a canvas and makes a PNG. While that is too large, or higher than 1200 pixels, it tries again with 80 % of the width, 12 times at most and not below 16 pixels. Returns the bytes in base64. Throws when the file is no picture or doesn't get small enough. Every mail carries its pictures, so they have to be small.

### `mail.module.css` and `mail-view.module.css`: the styles

`mail.module.css` is the first screen, imported as `own`: the empty box while it loads (`loading`), the note (`note`, `data-stopped` makes it orange), the groups (`group`) and the cards (`cards`, `card`, `fresh`, `unread`, `tags`, `off`, `drop`). The delete button of a card shows when the pointer is over it, when a key reaches it, and always on a touch screen. At `40rem` the link of the note goes below its text.

`mail-view.module.css` is a drawn mail, used by both screens: `mail` is the card of 560 points with the letters of a mail app, `row` and `part` put up to three parts beside each other with 14 points between them, `picture` and `noPicture` are for pictures, `small` is the small picture of the list.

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

## Things that bite

- `mail-view.tsx` and `page.cpp` hold the same numbers, and so do `fresh` and the list of kinds in `template.cpp`. Change both sides, or the editor shows another mail than the player gets.
- The list needs both answers. A server that gives the templates and not the accounts shows the text for `missing`.
- `MailNote` shows one thing at a time. A game with two problems shows the second one after the first is solved.
- A resting account says "stopped" also when others work. Its mails wait, they aren't lost.
- `card` has no more than six rows and one language. Never save it as a template, ask `GET template` for the whole one.
- `isCodeKind` decides which screen an address opens, so a template never gets one of these three words as its id. Its name can be one of them.
- After a delete, code that sends the template gets `unknown_template`, and mails that wait with it don't go out.
- Keep `framed` around every HTML that goes into a frame, and keep `sandbox=""` on the frame.

## How to change it

1. **Add a word for a new code of the server.** A refused save of an address goes into `saveErrors`, a step a mail can stop at into `stages` in `words.ts`, a code of a template route into `templateErrors` in `templates.ts`. A code without words gets a general text.
2. **Add a starter.** One entry in `starters` with a name the server takes: small letters, digits and dashes. Every parameter in its texts has to be in `parameters`.
3. **Offer another language.** One code in `languageCodes`. The name comes from the browser. For the last lines of the server add it to `kFoot` in `backend/src/game_mail/page.cpp`, without that they are in English. Is it written from right to left, add it to `isRightToLeft` and to the same list in `page.cpp`.
4. **Change how a part is drawn.** `boxOf` and `placeOf` here, and `cell` and `cell_html` in `page.cpp`.
5. **Add a guess for a provider.** One line in `guessPerDay`.
6. After any change add a line under Unreleased in `CHANGELOG.md`.
