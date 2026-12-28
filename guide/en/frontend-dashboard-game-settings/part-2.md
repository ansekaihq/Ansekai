# frontend-dashboard-game-settings — part 2: the Mail tab (the connected mail addresses)

## What this part is

Ansekai is a game backend with a web panel. This part is the Mail tab of the settings of a game, `/dashboard/games/<gameId>/settings?tab=mail`. The files are in `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings`.

The tab has one card, **Addresses**: the mail accounts the game sends from. The owner connects an account of a provider, sends a test and sees how the day goes. The mails themselves are designed on the [Mail page](../frontend-dashboard-game-mail/README.md).

Plain words:

- **SMTP**: the protocol a mail provider takes mails with. The provider gives a server name, a port, a user name and a password.
- **Address** or **account**: one connected mail account of a game, like `no-reply@yourgame.com`.
- **Main address**: the one that sends the codes of the players (forgotten password, proving and changing the email). Code that names no address sends from it too.

Mails go out through the account of the owner. Ansekai sends none of them through its own mail server.

## How it works from start to finish

```
/dashboard/games/G/settings?tab=mail       (page.tsx, see part 1)
   '-- MailAccounts   (client)
         GET  /api/game/mail?id=G            -> { accounts, most, testTo }
         Save    -> POST /api/game/mail/save    -> the same answer again
         Remove  -> POST /api/game/mail/delete  -> the same answer again
         Main    -> POST /api/game/mail/main    -> the same answer again
         Test    -> POST /api/game/mail/test    -> { test }
                    GET  /api/game/mail/test?id=G&test=N   every 700 ms until it isn't "waiting"
                    GET  /api/game/mail?id=G
```

From no address to a mail that works:

1. The owner presses "Connect an address" and types the address, the mail server, a user name, a password and how many mails the provider takes in a day.
2. The first address of a game becomes the main one by itself. It is "Not tested yet" and sends nothing.
3. "Send a test" sends a mail to the email of the owner's Ansekai account. When the mail server took it, the address is "Works" and the game can send from it. When it didn't, the row says at which step it stopped.
4. From then on the players can ask for codes, and code and Kumi can send the templates of the Mail page.

The Mail page leads here with a note when no address is connected, when one stopped or when the main one isn't tested.

## Files

### `mail-accounts.tsx`: the connected addresses

A client component. It holds the Addresses card, the dialog to connect or edit an address and the question before one is removed. The words for what the server says come from `../mail/words.ts`, see [the Mail page](../frontend-dashboard-game-mail/part-1.md#wordsts-what-the-codes-of-the-server-mean).

#### `type Account`
One address as the server sends it. There is no password in it. The Mail page and the Kumi editor use this type too.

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

What it renders: the card with a hint for an empty list, for a full plan or for a list with room; a `Row` per address; the dialog with the fields for the address players see, the sender name, the mail server, the port (`Segmented`), user name, password and mails a day; and `ConfirmDialog` before a removal, which says how many waiting mails go with the address. Below the password a line says that it is kept locked and never shown again, and that a key that can only send is better than the password of a mailbox. Leaving the server field fills in a guess for the mails of a day when that field is still empty (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (private)
One address. The tag says "Your plan has no room for it" (`overPlan`), "Waits" (it rests), "Works" (tested) or "Not tested yet", in this order. The address that sends the codes has a second tag. A bar shows `sentToday` out of `perDay`. Below it stands the result of a test, or else the last problem of the address (`stageText`). The buttons are "Send a test" (the dark one while nothing was tested), "Edit", "Send the codes from here" (not on the main address) and "Remove".

### `mail-accounts.module.css`: the styles of the tab

Imported as `own`. Groups: the round buttons (`add`, `save`, `actions`, `rowActions`, `remove`), the rows of the addresses with their tags and the bar of the day (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), the messages (`ok`, `note`, `problem`) and the dialog (`dialog`, `fields`, `ports`). At `40rem` the two columns of the dialog become one. With less motion wanted the bar doesn't slide.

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
| addresses of a game | Solo 1, Studio 5, Live no limit of the plan | from the server as `most`, 100 at most |
| tests | 10 an hour | the server counts them per account of the owner, with the ones of the editor |

## Things that bite

- An address sends nothing before a test went out. A change of the address, the server, the port, the user name or the password makes it "Not tested yet" again.
- The password goes one way: it is typed into the form and sent to the server, no answer has it. An edit with an empty password keeps the saved one, as long as server, port and user name stay the same.
- The password has to be typed again when server, port or user name change. It only goes to the server it was saved for.
- `sentToday` is the last 24 hours, not a day of the calendar.
- The last fifth of the mails of a day stays free for the codes of players. What code sends stops before that and waits.
- `change` replaces the whole page with the answer. Keep no copies of single addresses in other state; `form` is a copy on purpose, because it is being typed.
- A row shows the state of the last test until the address is saved again, also when the list says something newer.

## How to change it

1. **Add a field to an address.** Add it to `Account` and `Form` and to `empty`, add an input in the dialog, and read it in `save` of `backend/src/game_mail/routes.cpp`. When it changes where the password goes, add it to `moved` too.
2. **Add a port.** `ports` here and `kPorts` in `backend/src/game_mail/accounts.cpp`.
3. **Add a word for a new code of the server, or a guess for a provider.** Both are in `../mail/words.ts`.
4. After any change add a line under Unreleased in `CHANGELOG.md`.
