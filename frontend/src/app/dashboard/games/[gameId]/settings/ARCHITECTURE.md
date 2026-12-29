# Architecture: game Settings page

Folder: `frontend/src/app/dashboard/games/[gameId]/settings`. Detailed entries: `guide/en/frontend-dashboard-game-settings/part-1.md` (page, room regions, deploy keys) and `part-2.md` (mail addresses). Index: `guide/en/frontend-dashboard-game-settings/README.md`.

## Parts and how they talk

```
Next.js router
   |
 page.tsx  (server component, Suspense, no client JS of its own)
   |-- getGame / getBilling  (@/lib/auth, server side, in parallel)
   |-- the row of tabs, links with ?tab=
   |-- general: facts, SpendLimit (outside; only when billing.enabled), DeleteGame (outside)
   |-- regions: RoomRegions   ("use client")  --fetch--> /api/...  --rewrite--> backend
   |-- mail:    MailAccounts  ("use client")  --fetch--> /api/...  --rewrite--> backend
   |      '-- ReadyAddress: an address of ours, only where the admin turned them on
   |-- keys:    DeployKeys    ("use client")  --fetch--> /api/...  --rewrite--> backend
   `-- costs:   GameCosts     (server) -> getCosts() -> CostsView of components/costs, for this game only
```

Only the open tab is rendered. The cards do not talk to each other, each gets only `gameId` from `page.tsx`. `MailAccounts` takes the words for what the server says from `../mail/words.ts`, and the Mail page takes the type `Account` from here. For tests from an address of ours the editor of the mails also takes `PickTester` and `ready.ts`. The `/api/:path*` rewrite in `next.config.ts` sends their requests to the Ansekai main server, where `backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp`, `backend/src/auth/deploy_keys.cpp` and `backend/src/game_mail/routes.cpp` hold the routes. A game whose home is another server of the network is answered by that server for its mail, the main passes the call on. `/api/mail/...` is different: names, testers and the mails of a day belong to the account and count over all of its games, so the main answers it itself (`post_routes.cpp` and `testers.cpp`).

## Main data flows

Page load:
```
GET page?tab= -> await params, searchParams -> [getGame, getBilling] -> no game? redirect /dashboard
         -> HTML with the open tab -> browser hydrates -> its card loads its data
```

Region click:
```
click -> toggle(name) -> picked = next (optimistic)
      -> saving.current = saving.current.then(POST /api/game/rooms/regions)
            ok:   saved.current = body.active, notice "Saved."
            fail: picked = saved.current, problem text
```

Deploy key create:
```
"New key", or "Make the first one" while there is none (Empty of components/ui) -> make() -> dialog
form submit -> create() -> POST /api/deploy-keys/create {gameId,name,scopes}
            -> keys += answer.key ; secret = answer.secret -> dialog shows copy view
Done/close -> secret is gone for good (only the server hash remains)
```

Connect and test a mail address:
```
dialog -> POST /api/game/mail/save {accountId or "", address, senderName, host, port, username, password, perDay}
   ok      -> the whole page comes back -> setPage
   refused -> saveErrors[code]
"Send a test" -> POST /api/game/mail/test {accountId, language} -> {test: number}
   every 700 ms GET /api/game/mail/test?test=number -> waiting | sent | unsure | failed + stage + three digits
   done -> show it on the row, GET the page again
```

An address of ours:
```
GET /api/game/mail -> "ready": true (the server of the game knows them) -> askReady -> GET /api/mail/ready?game=
   {open: false}, or no answer -> no card. An address the game has already says that they are turned off, and can be removed
"Get an address" -> NameForm -> POST /api/game/mail/ready {name, senderName, replyTo} -> the page again, askReady again
testers          -> POST /api/mail/testers, /api/mail/testers/remove {address} -> the testers as they are now
"Send a test"    -> more than one tester: PickTester -> POST /api/game/mail/test {accountId, language, to} -> watched like every test
"Need more a day?" -> MoreForm -> POST /api/mail/limit {wanted, purpose} -> the question, the admin answers it on the page Mail
```

## State and where it lives

- React state in the browser only: `regions`, `picked`, `pings`, `paid`, `keys`, `secret`, the last answer about the addresses (`page`), what the main says about the address of ours (`ready`), the open form, the state of tests, dialogs. Refs `saving` (promise chain) and `saved` (rollback point).
- The password of a mail account is only in the form, from typing it until the dialog closes. No answer of the server has one.
- The open tab is in the address. Opening another one drops the state of the card before.
- The truth is in the backend database (regions, keys as hashes, mail accounts with locked passwords, billing). Nothing is written to files or browser storage here.

## Threads and locks

Browser is single threaded. The only ordering rule is the `saving` promise chain, which stops two region saves from racing. Pings run in parallel and write into `pings` as they arrive. Server locks are in the backend (outside this module).

## Failure and recovery

- Missing game: `redirect("/dashboard")`.
- Load failure: a message ("Couldn't load ...") and, for regions, nothing else rendered. The user reloads.
- Failed region save: rollback to `saved.current`.
- Failed Solo switch: error text (`balance_low` shows the dollar limit).
- Refused save of a mail address: words for the code, the form stays as it was typed.
- A mail test that fails says at which stage and what to do. The mail server's own text never comes to the panel, only its three digits. A test nobody hears of ends after 290 questions with "It took too long".
- The main doesn't answer when the tab opens: the card of our address is missing or says that it is turned off, the own accounts work. When it doesn't answer later the last numbers stay.
- A change of the address of ours that is refused says so in its own card, words from `readyErrors`.
- Clipboard blocked on copy: promise rejects, nothing shown (unclear: no catch in `copy`).
- Lost secret: cannot be recovered; delete the key and make a new one.

## Security boundaries

The browser trusts nothing it must enforce: the server validates names, scopes, key count (20), region count (plan max), unknown regions and access to the game. The UI only guides (disabled buttons, error texts). A deploy key reaches only its game, with its scopes. The secret never leaves React state except through the clipboard. A mail password goes to the server once and is kept locked there for one server, port and user name, a change of any of these asks for it again. The form says that it is kept locked, and advises a key that can only send in place of the password of a mailbox. The routes of the mail accounts take only the signed in owner, no deploy key gets there. For an address of ours the main decides everything again: whether a name could be somebody else, whether a tester said yes, how much goes out. The panel only shows it. Whether the backend checks ownership on each other route is in backend code (unclear: not read for this document).

## Performance limits

Page is one parallel pair of server calls. Each card makes 1-2 requests, only the card of the open tab; a mail test is asked for every 700 ms while it runs; pings are 1 warm-up plus 3 timed rounds per region with a probe. The number of regions and keys is small (keys max 20 per game).

## Tests

(unclear: this folder has no test files and no frontend `tests` or `e2e` folder was found.) The routes of the mail accounts are covered by `backend/tests/e2e/game_mail.py`, those of an address of ours by `ready_mail.py`.

## How to add / change

- New scope: edit `Scope` and `scopes` in `deploy-keys.tsx`; the backend must accept it.
- New tab: an entry in `tabs` and a line below the `nav` in `page.tsx`. Keep the ids, other pages link to `?tab=mail`.
- New card: new file here, import in `page.tsx` in its tab, reuse `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error`.
- New region error text: add to `problems` in `room-regions.tsx`.
- New field of a mail address: `Account`, `Form`, `empty`, an input in the dialog, `save` in `backend/src/game_mail/routes.cpp`; also `moved` when the password must be typed again for it.
- New number or state of an address of ours: `overview` in `backend/src/game_mail/post.cpp`, `ReadyMail` in `ready.ts`, then `ready-address.tsx`. A new code of the server gets its words in `readyErrors`.
- Price multiplier: `multiplierOf` is a copy of the server rule; change both.
- Ping colors: `speedOf` in `src/lib/ping.ts` and the `data-speed` CSS in `dashboard.module.css`.
- Never replace the `saving` chain with parallel fetches.
