# frontend-dashboard-game-mail, part 1: addresses, templates and the look of the codes

## What this part is

Ansekai is a game backend with a web panel. This part is the first screen of the Mail page of a game, `/dashboard/games/<gameId>/mail`. The files are in `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`.

The screen has three cards:

1. **Addresses**: the mail accounts the game sends from. The owner connects an account of a provider, sends a test and sees how the day goes.
2. **Templates**: the mails the code of the game can send, each with a name. The designer behind them is in [part 2](part-2.md).
3. **Mails with codes**: the color and the logo of the mails for a forgotten password and for proving or changing the email. Their words are the ones of the server.

Mails go out through the account of the owner. Ansekai sends none of them through its own mail server.

## How it works from start to finish

```
/dashboard/games/G/mail                    (page.tsx, server component)
   getGame(G)  -> not found? redirect /dashboard
   |-- MailAccounts   (client)
   |     GET  /api/game/mail?id=G            -> { accounts, most, testTo }
   |     Save    -> POST /api/game/mail/save    -> the same answer again
   |     Remove  -> POST /api/game/mail/delete  -> the same answer again
   |     Main    -> POST /api/game/mail/main    -> the same answer again
   |     Test    -> POST /api/game/mail/test    -> { test }
   |                GET  /api/game/mail/test?id=G&test=N   every 700 ms until it isn't "waiting"
   |                GET  /api/game/mail?id=G
   '-- MailTemplates  (client)
         GET  /api/game/mail/templates?id=G  -> { templates, look, reach }
         Delete  -> POST /api/game/mail/template/delete -> the same answer again
         '-- MailLook (client), start = look
               POST /api/game/mail/preview  { gameId, look }   300 ms after a change
               POST /api/game/mail/image    { gameId, data }   -> { image }
               POST /api/game/mail/look     { gameId, accent, logo }
```

From an empty page to a mail that works:

1. The owner presses "Connect an address" and types the address, the mail server, a user name, a password and how many mails the provider takes in a day.
2. The first address of a game becomes the main one by itself. It is "Not tested yet" and sends nothing.
3. "Send a test" sends a mail to the email of the owner's Ansekai account. When the mail server took it, the address is "Works" and the game can send from it. When it didn't, the row says at which step it stopped.
4. From then on the players can ask for codes, and code and Kumi can send the templates.

## Files

### `page.tsx`: the server page of Mail

#### `metadata`
Title "Mail · Ansekai".

#### `Mail({ params })` (private async server component)
Awaits `params` for the `gameId` and calls `getGame`. Without a game it redirects to `/dashboard`. Then it renders the title, the subtitle "Connect your own mail account and <game name> writes to its players from your address.", `MailAccounts` and `MailTemplates`. Mail has no settings gear, because no game client calls it as a module.

#### `MailPage({ params })` (default export)
Wraps `Mail` in `<Suspense fallback={null}>`.

### `mail-accounts.tsx`: the connected addresses

A client component. It holds the Addresses card, the dialog to connect or edit an address and the question before one is removed.

#### `type Account`
One address as the server sends it. There is no password in it.

| Field | Meaning |
|---|---|
| `id`, `address`, `senderName` | who sends |
| `host`, `port`, `username` | where the mail server is and who signs in there |
| `perDay` | how many mails the provider takes in a day, the owner typed it |
| `main` | sends the codes, and what code sends without naming an address |
| `tested` | a test went out with these settings |
| `overPlan` | the plan has fewer addresses than the game, this one waits |
| `restUntil` | set while the address rests after an error of the mail server |
| `lastStage`, `lastCode`, `lastErrorAt` | where the last mail stopped, and the three digits the mail server said |
| `lastSentAt`, `sentToday`, `waiting` | how the sending goes, `sentToday` counts the last 24 hours |

#### `type Page`, `type Form`, `type TestState` (private)
`Page` is the answer of the server: `accounts`, `most` (how many addresses the plan has for one game) and `testTo` (the email a test goes to). `Form` is what the dialog holds, every field a text. `TestState` is `{ state, stage, code }`, where `state` is `waiting`, `sent`, `unsure` or `failed`.

#### `empty`, `ports`, `askEvery`, `looks` (constants)
`empty` is the form for a new address with port 465. `ports` are the three ports the server takes: 465, 587 and 2525. `askEvery` is 700 ms between two questions about a test, `looks` is 290 of them at most, about three and a half minutes.

#### `MailAccounts({ gameId })`
State: `page` (null until loaded), `missing` (it didn't load), `form` (null while the dialog is closed), `removing` (the address in the question), `pending`, `error`, `tests` (the state of a test per address). `dialog` is the ref of the `<dialog>`.

- Load effect: `GET /api/game/mail?id=`. A failure sets `missing`, and the card becomes a text that says so. An answer that comes after the page is gone is left out (`here`).
- Dialog effect: when `form` is set, `showModal()`.
- `change(route, body)`: POSTs `{ gameId, ...body }` to `/api/game/mail/<route>` (`save`, `delete` or `main`). The answer is the whole page and replaces `page`. A refused one is put into words with `saveErrors`. Returns whether it worked.
- `test(account)`: POSTs `/api/game/mail/test` with the account and `language: "en"`. The answer has a number, and every 700 ms the page asks what became of it. When the state isn't `waiting` any more it is shown on the row and the page loads the list again, so the tag of the address is right. After 290 questions, or without a network, it shows `late`. Before the test starts two codes have words of their own: `too_many_requests` (ten tests an hour) and `test_waits` (the last one is on its way).
- `submit(event)`: saves the form with `port` and `perDay` as numbers. When it worked, the state of an old test of this address goes away and the dialog closes.
- `set(change)`: puts a part into the form.
- `editing`, `moved`, `full` (computed at each render): the address that is edited; whether server, port or user name are other ones than the saved ones, then the password has to be typed again; whether the plan has no room for another address, then the button is off.

What it renders: the card with a hint for an empty list, for a full plan or for a list with room; a `Row` per address; the dialog with the fields for the address players see, the sender name, the mail server, the port (`Segmented`), user name, password and mails a day; and `ConfirmDialog` before a removal, which says how many waiting mails go with the address. Leaving the server field fills in a guess for the mails of a day when that field is still empty (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (private)
One address. The tag says "Your plan has no room for it" (`overPlan`), "Waits" (it rests), "Works" (tested) or "Not tested yet", in this order. The address that sends the codes has a second tag. A bar shows `sentToday` out of `perDay`. Below it stands the result of a test, or else the last problem of the address (`stageText`). The buttons are "Send a test" (the dark one while nothing was tested), "Edit", "Send the codes from here" (not on the main address) and "Remove".

### `words.ts`: what the codes of the server mean

The mail server's own text never comes to the panel. The server sends the name of the step and the three digits of the answer, and this file turns them into something an owner can act on.

#### `saveErrors`
The words for a refused save: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `password_needed`, `address_taken`, `address_of_site`, `too_many_accounts`, `account_not_found`, `no_key_file`, `too_many_requests`, `region_updating`.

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

### `mail-templates.tsx`: the list of templates

#### `MailTemplates({ gameId })`
State: `page` (null until loaded), `removing`, `pending`, `error`. The load effect asks `GET /api/game/mail/templates?id=`. Until it is there the component renders nothing, the card above says already when the page doesn't load.

- `remove(template)`: POSTs `/api/game/mail/template/delete`, the answer is the list as it is now. Errors go through `templateErrors`.

What it renders: the Templates card with a link to `/mail/new`; a line that says how many players of the game with an email can get such mails (`reach.verified` of `reach.players`); one row per template with its color, name, subject, when it was changed and how many players turned it off, as a link to its designer, and a Delete button that asks first. Below the card stands `MailLook` with the look of the answer.

### `mail-look.tsx`: the look of the mails with codes

#### `previewAfter`
300 ms: the preview is asked for that long after the last change.

#### `MailLook({ gameId, start })`
State: `saved` and `look` (both `{ accent, logo }`), `html`, `pending`, `error`. `changed` compares the two, the Save button is off without a change.

- Preview effect: 300 ms after `look` changes it POSTs `/api/game/mail/preview` with `{ gameId, look }` and puts the HTML through `framed`. A newer change ends the request before it. The mail in the preview has a sample code.
- `send(route, body)`: POSTs to `look` or `image`, puts a refusal into words and returns the answer or null.
- `pick(file)`: makes a PNG of the picture, 480 pixels wide at most, sends it to `image` and puts the id it gets into `look`. A file the browser can't read as a picture gives a text.
- `save()`: sends color and logo to `look`.

What it renders: a color field, a button to pick a logo, a button to go without one, and the preview in an `<iframe>`.

### `templates.ts`: what a template is made of

A plain module without React, used by both screens.

#### Types
- `PartType`: `heading`, `text`, `button`, `code`, `image`, `line`, `space`. `Part` is `{ type, text?, url?, image? }`: `text` is the label of a button and what a picture shows, `image` is the id of a picture.
- `ParameterKind`: `text` (the code wrote it), `player` (a player typed it), `link` (the end of an address). `Parameter` is `{ name, kind, sample, most }`: `sample` stands in the preview, `most` is how many letters the value can have.
- `Content` is a whole template: `subject`, `accent`, `background`, `language` (`en` or `tr`, for the last lines the server writes), `parameters`, `parts`. `Template` adds `id`, `name` and `version`.
- `Listed` is a row of the list, its `parameters` are the names joined with commas. `Look` is `{ accent, logo }`. `TemplatesPage` is the answer of `GET /api/game/mail/templates`.

#### `guard` (private) and `framed(html)`
`framed` puts a Content Security Policy into the head of the HTML before the frame gets it: no scripts, no requests, only pictures that are in the HTML and its own styles. Links open nowhere, because the frame is `sandbox=""`. The server made the HTML from checked parts already, the frame is a second lock.

#### `partNames`, `kindNames`
What the parts and the kinds of parameters are called on the page, for example `code` is "Code box" and `player` is "Typed by a player".

#### `templateErrors`
The words for the codes of the template routes, from `invalid_name` and `name_taken` to `mail_too_large` and `too_many_templates`. The designer and the list use the same ones.

#### `starters`
Three templates to start from: `gift` (name `gift-code`, with the parameters `player` and `code`), `ban` (name `account-notice`, with `player`, `reason` and `until`) and `empty`. The two private constants `look` and `player` are the colors and the first parameter they share.

### `picture.ts`: a small PNG from any picture

#### `mostBytes`, `widest`
195,000 bytes and 1000 pixels. The server takes 200 KB for a picture.

#### `pictureOf(file, most = widest)`
Reads the file with `createImageBitmap`, draws it on a canvas and makes a PNG. While that is too large, or higher than 1200 pixels, it tries again with 80 % of the width, 12 times at most and not below 16 pixels. Returns the bytes in base64. Throws when the file is no picture or doesn't get small enough. Every mail carries its pictures, so they have to be small.

### `mail.module.css`: the styles of the first screen

Imported as `own`. Groups: the round buttons (`add`, `save`, `actions`, `rowActions`, `remove`, `drop`, `file`), the rows of the addresses with their tags and the bar of the day (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), the messages (`ok`, `note`, `problem`), the dialog (`dialog`, `fields`, `ports`), the list of templates (`templates`, `when`, `reach`) and the look of the codes (`codeLook`, `codeFields`). At `40rem` the two columns become one. With less motion wanted the bar doesn't slide.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `ports` | 465, 587, 2525 | the ports of a mail server |
| `askEvery` / `looks` | 700 ms / 290 | how a test is watched |
| address field | at most 254 letters | HTML attribute |
| sender name field | at most 60 letters | HTML attribute |
| server field | at most 253 letters | HTML attribute |
| user name and password fields | at most 256 letters | HTML attribute |
| mails a day | 1 to 10,000,000 | HTML attribute |
| `previewAfter` (mail-look) | 300 ms | wait after a change |
| logo | 480 pixels wide | `pick` |
| `mostBytes` / `widest` | 195,000 bytes / 1000 pixels | `pictureOf` |
| addresses of a game | Solo 1, Studio 5, Live no limit of the plan | from the server as `most`, 100 at most |
| tests | 10 an hour | the server counts them per account of the owner |

## Things that bite

- An address sends nothing before a test went out. A change of the address, the server, the port, the user name or the password makes it "Not tested yet" again.
- The password has to be typed again when server, port or user name change. It only goes to the server it was saved for.
- `sentToday` is the last 24 hours, not a day of the calendar.
- The last fifth of the mails of a day stays free for the codes of players. What code sends stops before that and waits.
- `change` replaces the whole page with the answer. Keep no copies of single addresses in other state; `form` is a copy on purpose, because it is being typed.
- A row shows the state of the last test until the address is saved again, also when the list says something newer.
- Keep `framed` around every HTML that goes into a frame, and keep `sandbox=""` on the frame.
- `MailLook` reads `start` once. It is mounted when the list is there, so it starts with the saved look.

## How to change it

1. **Add a word for a new code of the server.** A refused save goes into `saveErrors`, a step a mail can stop at into `stages` in `words.ts`, a code of a template route into `templateErrors` in `templates.ts`. A code without words gets a general text.
2. **Add a field to an address.** Add it to `Account` and `Form` and to `empty`, add an input in the dialog, and read it in `save` of `backend/src/game_mail/routes.cpp`. When it changes where the password goes, add it to `moved` too.
3. **Add a guess for a provider.** One line in `guessPerDay`.
4. **Add a port.** `ports` here and `kPorts` in `backend/src/game_mail/accounts.cpp`.
5. **Add a starter.** One entry in `starters` with a name the server takes: small letters, digits and dashes. Every parameter in its texts has to be in `parameters`.
6. After any change add a line under Unreleased in `CHANGELOG.md`.
