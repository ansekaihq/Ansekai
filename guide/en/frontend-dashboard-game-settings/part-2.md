# frontend-dashboard-game-settings — part 2: the Mail tab (the mail addresses of a game)

## What this part is

Ansekai is a game backend with a web panel. This part is the Mail tab of the settings of a game, `/dashboard/games/<gameId>/settings?tab=mail`. The files are in `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings`.

A game can send from two kinds of addresses, and each has a card:

- **Address from Ansekai**: a name below a domain of the server, like `yourgame@ansekai.games`. The owner only picks the name. The card is there when the admin of the server turned these addresses on.
- **Your own mail accounts**: accounts of a mail provider the owner has already. Without the first card this one is called "Addresses".

In both the owner sends a test and sees how the day goes. The mails themselves are designed on the [Mail page](../frontend-dashboard-game-mail/README.md).

Plain words:

- **SMTP**: the protocol a mail provider takes mails with. The provider gives a server name, a port, a user name and a password.
- **Own account**: one connected mail account of a game, like `no-reply@yourgame.com`.
- **Address from Ansekai**: in the code `ready`, because it works at once. A game has one at most.
- **Tester**: somebody who said yes to test mails of this developer. Tests from an address of Ansekai go to nobody else.
- **Main address**: the one that sends the codes of the players (forgotten password, proving and changing the email). Code that names no address sends from it too.

The mails of an own account go out through the provider of the owner. Those of an address from Ansekai go over the main server and Amazon SES, and each costs a little. How the servers do that is in [part 3 of the mails](../backend-game-mail/part-3.md).

## How it works from start to finish

```
/dashboard/games/G/settings?tab=mail       (page.tsx, see part 1)
   '-- MailAccounts   (client)
         GET  /api/game/mail?id=G            -> { accounts, most, testTo, ready }
         Save    -> POST /api/game/mail/save    -> the same answer again
         Remove  -> POST /api/game/mail/delete  -> the same answer again
         Main    -> POST /api/game/mail/main    -> the same answer again
         Test    -> POST /api/game/mail/test    -> { test }
                    GET  /api/game/mail/test?id=G&test=N   every 700 ms until it isn't "waiting"
                    GET  /api/game/mail?id=G
         '-- ReadyAddress    only with an answer of the main:
               GET  /api/mail/ready?game=G      -> the name, the day, the testers, what holds it back
               Name    -> POST /api/game/mail/ready    -> the answer of /api/game/mail again
               Testers -> POST /api/mail/testers and /api/mail/testers/remove -> { testers }
               More    -> POST /api/mail/limit         -> { request }
```

`/api/game/mail...` is answered by the server the game lives on. `/api/mail/...` is answered by the main, because a day counts for all games of the account together.

From no address to a mail that works, with an own account:

1. The owner presses "Connect an address" and types the address, the mail server, a user name, a password and how many mails the provider takes in a day.
2. The first address of a game becomes the main one by itself. It is "Not tested yet" and sends nothing.
3. "Send a test" sends a mail to the email of the owner's Ansekai account. When the mail server took it, the address is "Works" and the game can send from it. When it didn't, the row says at which step it stopped.
4. From then on the players can ask for codes, and code and Kumi can send the templates of the Mail page.

With an address from Ansekai it is shorter:

1. "Get an address" asks for the name before the @, the name of the sender and who gets answers. It works at once, without a test, and becomes the main address when the game has none.
2. On a plan without mails a day, like Solo, it only sends tests, so it doesn't become the main one there. On every other plan it sends to players, and a game without a main address gets it as one by itself.
3. Tests go to the owner. Everybody else gets an invitation first and has to say yes.

The Mail page leads here with a note when the game has no address, when an own account stopped, or when no address sends the codes.

## Files

### `mail-accounts.tsx`: the connected addresses

A client component, the whole Mail tab. It loads both kinds of addresses, holds the card of the own accounts, the dialog to connect or edit one and the question before one is removed. The other card is [`ReadyAddress`](#ready-addresstsx-the-address-from-ansekai). The words for what the server says come from `../mail/words.ts`, see [the Mail page](../frontend-dashboard-game-mail/part-1.md#wordsts-what-the-codes-of-the-server-mean).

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
| `kind` | `ready` is an address from Ansekai, `own` a mail account of the owner. A server of an older version doesn't send it |
| `replyTo` | where answers go, only of an address from Ansekai |
| `textsRestUntil` | set while only the mails of code wait and codes go on |

#### `type Page`, `type Form` (private), `type TestState`
`Page` is the answer of the server: `accounts`, `most` (how many own accounts the plan has for one game), `testTo` (the email a test goes to) and `ready` (the server of the game knows addresses from Ansekai). `Form` is what the dialog holds, every field a text. `TestState` is `{ state, stage, code, to }`, where `state` is `waiting`, `sent`, `unsure` or `failed` and `to` the tester it went to. `ReadyAddress` uses it too.

#### `empty`, `ports`, `askEvery`, `looks` (constants)
`empty` is the form for a new address with port 465. `ports` are the three ports the server takes: 465, 587 and 2525. `askEvery` is 700 ms between two questions about a test, `looks` is 290 of them at most, about three and a half minutes.

#### `MailAccounts({ gameId })`
State: `page` (null until loaded), `ready` (what the main says about the address from Ansekai, null without it), `missing` (the page didn't load), `form` (null while the dialog is closed), `removing` (the address in the question), `pending`, `error` (of the own accounts), `readyError` (of the other card), `tests` (the state of a test per address). `dialog` is the ref of the `<dialog>`.

- Load effect: `GET /api/game/mail?id=`, and `askReady` when the answer says `ready`. A failure of the first sets `missing`, and the card becomes a text that says so. An answer that comes after the page is gone is left out (`here`).
- Dialog effect: when `form` is set, `showModal()`.
- `change(route, body, tell)`: POSTs `{ gameId, ...body }` to `/api/game/mail/<route>` (`save`, `ready`, `delete` or `main`). The answer is the whole page and replaces `page`. A refused one is put into words with `saveErrors` or `readyErrors`, or goes to `tell` when the card of the other address asked. Returns whether it worked.
- `tellOurs(word)`: the words for a refusal, in the card of the address from Ansekai.
- `lookAgain()`: asks the main again after a change or a test, its numbers are other ones then. Without an answer the last ones stay.
- `test(account, to)`: POSTs `/api/game/mail/test` with the account and `language: "en"`, and with `to` for a tester. The answer has a number, and every 700 ms the page asks what became of it. When the state isn't `waiting` any more it is shown on the row and the page loads the list again, so the tag of the address is right. After 290 questions, or without a network, it shows `late`. What stops a test before it starts has its words in `testErrors`, like `test_waits` (the last one is on its way).
- `submit(event)`: saves the form with `port` and `perDay` as numbers. When it worked, the state of an old test of this address goes away and the dialog closes.
- `set(change)`: puts a part into the form.
- `ours`, `accounts`, `editing`, `moved`, `full` (computed at each render): the address from Ansekai; the own accounts, which are all others; the address that is edited; whether server, port or user name are other ones than the saved ones, then the password has to be typed again; whether the plan has no room for another own account, then the button is off. An address from Ansekai takes no place of the plan.

What it renders: `ReadyAddress` when the main answered, or a small card with the tag "Turned off" when the game has such an address and the admin turned them off (it says that waiting mails still go out when they are turned on again within three days, and "Remove" is its only button); the card of the own accounts with a hint for an empty list, for a full plan or for a list with room; a `Row` per address; the dialog with the fields for the address players see, the sender name, the mail server, the port (`Segmented`), user name, password and mails a day; and `ConfirmDialog` before a removal, which says how many waiting mails go with the address. Below the password a line says that it is kept locked and never shown again, and that a key that can only send is better than the password of a mailbox. Leaving the server field fills in a guess for the mails of a day when that field is still empty (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (private)
One address. The tag says "Your plan has no room for it" (`overPlan`), "Waits" (it rests), "Works" (tested) or "Not tested yet", in this order. The address that sends the codes has a second tag. A bar shows `sentToday` out of `perDay`. Below it stands the result of a test, or else the last problem of the address (`stageText`). The buttons are "Send a test" (the dark one while nothing was tested), "Edit", "Send the codes from here" (not on the main address) and "Remove".

### `ready-address.tsx`: the address from Ansekai

A client component, drawn by `MailAccounts`. It keeps no copy of the numbers of the main: `ready` comes in and changes go up through `onChange`.

#### `ReadyAddressProps`, `number`, `post(route, body)` (private)
The props are `ready` (what the main says), `account` (the row of the address, missing while the game has none), `test`, `error`, `pending` and the functions `onSave`, `onTest`, `onMain`, `onRemove` and `onChange`. `post` sends JSON to `/api/mail/<route>` and gives back whether it worked and the answer.

#### `ReadyAddress(props)`
Without an address: a line that says what one is and what 1,000 mails cost, and "Get an address". With one: the address, who gets answers, its tags, the day, everything that holds it back, the result of a test, and the buttons "Send a test", "Edit", "Send the codes from here" and "Remove". Below stand the testers.

- With more than one tester "Send a test" opens `PickTester`, else the test goes to the owner at once.
- "Send the codes from here" is missing on the main address and on a plan that only sends tests.
- A name the admin took away says so: the owner removes the address and gets one with another name.
- An answer address that is no tester any more is shown as nobody.
- The question before "Remove" says how many mails wait for it, and that the name stays with this game.

#### `waits(account)`, `State({ ready, account })`, `stoppedText(ready)` (private)
`State` is the tag. The first of these that is true counts: "Taken away", "Stopped", "Only codes" (mails of code are stopped), "Only tests" (a plan without mails a day), "Waits" (the day is used up), "Only codes today" (the part for mails of code is used up), "Waits" (it rests for a moment), "Works". `stoppedText` says why it was stopped (spam, addresses that don't exist, Amazon, by hand) and what goes on.

#### `Day({ ready, account })` (private)
The bar of the last 24 hours. Three quarters are for what code sends, the last quarter is kept for codes and drawn apart. The text below says how many are gone, how many of them came from other games of the account, and how many wait.

#### `More({ ready, onAsk })` (private)
The line that leads to `MoreForm`. While a question waits it says how many were asked for instead, and after a no it says that first. On a plan without mails a day it asks whether the game needs to write to players. It is missing when the name was taken away or all mails are stopped, a higher number would change nothing then.

#### `Testers({ ready, onChange })` (private)
The list of the testers with their state, a field to invite somebody, "Invite again" when an invitation got no answer, and "Remove". Every answer is the whole list. Words for a refusal come from `readyErrors`.

#### `useOpenDialog()` (private)
A `<dialog>` that opens at once. A press beside it closes it, but not one that began inside, like marking a text up to the edge.

#### `NameForm(props)` (private)
The dialog for the name, the sender and the answers. The name can't be changed any more once a player got a mail (`ready.used`), players know it then. Tests don't count. Answers go to nobody, to the owner or to a tester. A refusal stays in the dialog as words.

#### `MoreForm({ ready, onChange, onClose })` (private)
The dialog for more mails a day: a number above the one of now and what they are for. The admin answers it, the developer gets a mail.

### `pick-tester.tsx`: who gets a test

#### `PickTester({ testers, onPick, onClose })`
A dialog with a button for each tester who said yes, the owner first. One who got five tests in the last 24 hours can't be picked. The editor of the mails uses it as well.

### `ready.ts`: what the main knows about it

#### `type Tester`, `type ReadyMail`
`Tester` is `{ address, own, state, left, again }`: `own` is the owner, `state` is `confirmed`, `invited` or `late` (the invitation ran out), `left` how many tests are left today, `again` whether another invitation may go out. `ReadyMail` is the answer of the main:

| Field | Meaning |
|---|---|
| `domain`, `name`, `used` | the domain of all these addresses, the name of this game or null, whether a player got a mail from it |
| `day`, `textsDay` | mails a day of the account, and how many of them code may send. 0 sends only tests |
| `sent`, `sentHere` | gone in the last 24 hours, of all games and of this one |
| `tests`, `testsDay` | the same for tests |
| `full` | all games of the server together sent so much that mails of code wait |
| `stopped`, `stoppedWhy` | `texts` or `all`, and `bounces`, `complaints`, `amazon` or `admin` |
| `testers`, `request` | who gets tests, and the last question for more mails |
| `dollarsPerThousand` | the price |

#### `askReady(gameId)`, `readersOf(ready)`
`askReady` is `GET /api/mail/ready`. It gives null when the admin didn't turn the addresses on, when the main is older or doesn't answer. `readersOf` are the testers who said yes, with the owner.

### `mail-accounts.module.css`: the styles of the tab

Imported as `own` by all three components. Groups: the round buttons (`add`, `save`, `actions`, `rowActions`, `remove`), the rows of the addresses with their tags and the bar of the day (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), the messages (`ok`, `note`, `problem`), the dialog (`dialog`, `fields`, `ports`), and for an address from Ansekai the day with its kept part (`quota`, `wide`, `kept`, `gone`, `numbers`, `more`), the testers (`testers`, `invite`), the list to pick one (`pick`, `readers`) and the field with the domain behind it (`suffixed`). At `40rem` the two columns of the dialog become one. With less motion wanted the bar doesn't slide.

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
| own accounts of a game | Solo 1, Studio 5, Live no limit of the plan, others as the admin made them | from the server as `most`, 100 at most |
| addresses from Ansekai | 1 for a game | beside the own accounts |
| the name before the @ | 3 to 32 letters, digits and single hyphens | the server checks it |
| mails a day from Ansekai | Solo only tests, Studio 1,000, Live 10,000, others as the admin made them | from the main as `day`, more on request |
| testers | 10, five tests a day each, 100 for the account | the main counts them |
| invitations | 10 a day, one a day for an address | the main counts them |
| `dollarsPerThousand` | $0.20 | from the main |
| what more mails are for | at most 1000 letters | HTML attribute |
| tests of an own account | 10 an hour | the server counts them per account of the owner, with the ones of the editor |

## Things that bite

- An own account sends nothing before a test went out. A change of the address, the server, the port, the user name or the password makes it "Not tested yet" again.
- The password goes one way: it is typed into the form and sent to the server, no answer has it. An edit with an empty password keeps the saved one, as long as server, port and user name stay the same.
- The password has to be typed again when server, port or user name change. It only goes to the server it was saved for.
- `sentToday` is the last 24 hours, not a day of the calendar.
- The last fifth of the mails of a day of an own account stays free for the codes of players, of an address from Ansekai the last quarter. What code sends stops before that and waits.
- The card of the address from Ansekai has two sources: the row of the game (`account`) and the numbers of the main (`ready`). After a change ask both again, `lookAgain` is for the second.
- The day of an address from Ansekai counts all games of the account. A game that sent nothing can stand before a full day.
- `kind` and `ready` are missing on a server of an older version. Everything here has to work without them, the panel gets its update first.
- What code sends from an address of Ansekai only goes to players who proved their email with a code that came from Ansekai. A code over an own account doesn't count, the server it goes over can read it.
- `change` replaces the whole page with the answer. Keep no copies of single addresses in other state; `form` is a copy on purpose, because it is being typed.
- A row shows the state of the last test until the address is saved again, also when the list says something newer.

## How to change it

1. **Add a field to an address.** Add it to `Account` and `Form` and to `empty`, add an input in the dialog, and read it in `save` of `backend/src/game_mail/routes.cpp`. When it changes where the password goes, add it to `moved` too.
2. **Add a port.** `ports` here and `kPorts` in `backend/src/game_mail/accounts.cpp`.
3. **Add a word for a new code of the server, or a guess for a provider.** Both are in `../mail/words.ts`, for an address from Ansekai in `readyErrors` and `testErrors`.
4. After any change add a line under Unreleased in `CHANGELOG.md`.
