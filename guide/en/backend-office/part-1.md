# backend-office — part 1: papers, rules and catching up

## What this part is

The code that knows which machine is the main of a network and brings a main back out of a copy: `office/rules`, `office/papers`, `office/round`, `office/restore`, and the part of the billing that asks Paddle, `billing/catch_up`. [README](README.md) has the words and the picture.

## Files

### rules.cpp: the rules

Namespace `ansekai::office::rules`. No database, no network, no clock: whoever calls gives the time in seconds.

#### `struct Paper`, `read_paper(text)`
What the root key signed: `network`, `name` of the main, `key` (Ed25519, hex), `number`, `made_at`, `copy_at`. `read_paper` gives nothing when a field is missing, the number is under 2 or over a billion, the key isn't one, the text is over 2 KB, or it doesn't say `"paper": "ansekai-office"`. The root key signs lists of release keys too, none of them passes for a paper.

#### `newer(one, other)`
The higher number wins. Of two with one number the one made later wins, then the key decides, so every server comes to the same answer.

#### `struct Runs`, `heard_twice(runs, run, before, now, silent)`
Every start of a main has a random name, `run`, and tells the last eight before it, `before`. A node remembers the start it heard last. The next start has to name it. A start that doesn't, or one that was replaced and speaks again, means that two machines run on copies of one disk: the answer is true for both, and stays true for twice the time of `silent`. Once the other one was quiet for `silent` (three questions) any start is believed.

#### `struct Said`, `says_yes(said, number)`
Whether an answer of a member is a yes: it answered, it checked who asks (`proven`), it hears no second machine, and it knows no higher number. A release that has no such route (`older`) is a yes.

#### `may_send(members, yes)`, `may_charge(members, yes)`
One yes is enough to send, more than half of the members to charge. Two halves of a network that is cut in two can never both charge. A main without other members may do both.

#### `compare_games(here, there, since)`
`here` are the games the main knows, `there` what each node says it holds. Gives `back` (unknown here, held by one), `twice` (an id or a key that two claim, or that is somebody else's here), `deleted` (its home deleted it), `missing` (its home doesn't know it) and `before` (unknown here and older than `since`: it was taken away on the main before the copy was made, like with an account its owner closed, so it stays away). A node only speaks for games whose home it is.

### papers.cpp: who is the main

Namespace `ansekai::office::papers`, and `ansekai::office::number(database)`: of a main the number it stands under itself, of a node the highest it knows.

#### `start(database)`
Runs before the migrations and before a port opens, so it reads only columns every release has and works without the schema `office`. It loads the papers, takes the paper out of the file beside the database when that one is newer, and asks every member once. After it `closed()` says why this server isn't the main, or nothing. `is_closed()` is the same as yes or no, quick enough for each request. `note_start` writes this start down once the migrations ran.

#### `look_around(database)`
The same question once a minute. An answer only `counts` when this main let the server in itself, so it has a secret in `network_members`: a name gossip brought is told and never counted. It also raises and clears the alerts "Too few servers say that this is the main" (after ten questions) and "Two machines run as the main of this network".

#### `may_send()`, `may_charge(database)`
`may_send` looks at when a member said yes last and is quick. `may_charge` asks now, and says no in the first two questions after a start.

#### `signing_key(member)`, `order_key()`
The key of the tickets of the main (`network/homes.cpp`). Once a member knows the paper its tickets are signed with the key in it (`office.told`), and `order_key` is what a server checks tickets with. Empty means: the key of the tickets, as in a network without a paper. `forget(database, member)` drops what is known about a member that was taken out.

#### `proof_of(text)`, `proven(proof, text)`
A signature with the key of the paper over a text, for the answer with the keys of gossip. A server that knows a paper refuses an answer without it.

#### `shown()`, `hear(paper)`
The highest paper as others get it, and one that somebody showed. A node puts its paper into the question for the keys of gossip, so an old main hears of the new one from every node.

#### `take(database, body, signature, private_key)`
Makes a paper the one of this server. Throws when the root key didn't sign it, when it is of another network or main, when the key beside it isn't the one it names, or when the database knows the same number or a higher one.

#### `count_money`, `keep_money`, `older_database`, `take_money`
`office.here.money` goes up with each charge and each event of Paddle, `/var/lib/ansekai/office.json` gets the same number, for a charge before the card is touched. When the file has more at a start, somebody put an older database under the server.

#### `said(database)`
What `ansekai --office` prints: `number`, `name`, `role`, `paper` (its fields with `body` and `signature`, or null), `closed`, `why`.

#### The route `POST /api/network/office/state`
Body: `network`, and what the caller has of `paper`, `signature`; a main adds `name`, `number`, `run`, `before`, `time`, `proof`. Answer: `number`, `paper`, `signature`, `proven`, and `twice` for a proven main. With the key of the network in `X-Ansekai-Network-Key`, or as the proven main, also `name`, `role`, `heardAt` (seconds, when the main was heard), `out` (names that were taken out), `members`, `cameBack`. `409 another_network` for a question about another network.

### round.cpp: catching up

Namespace `ansekai::office::round`.

#### `begin(database)`
After the migrations: writes down this start, looks for an older database, and puts off the mails of before the start while nobody said yes.

#### `run(stop)`
The thread. Each minute it asks the members (`papers::look_around`), lets the mails go once somebody said yes, greets a node that came back out of a copy, and does the parts that wait. `ask_holds` asks one server for all of its games: every page but the last one has to be full, and all of them come within the time between two questions. After it the members are asked again when it is time.

#### `may_tell(database, user_id, server)`
Whether a node may hear of an account now: not before that node said what it holds, and not while the account is in `office.apart`.

#### `catch_up_since(database, copy_at)`, `renew_numbers(database, drop_mails)`
What a database out of a copy needs: every sequence goes up by a million, mails that waited are dropped (those of games count as unsure, so code that names its mails sends none twice), charges are held, and the parts wait. A node only gets new numbers.

#### `again(database)`
All parts wait once more and charges are held, like after an account came back with `--gap`.

#### The routes
`POST /api/network/office/holds` on a node, with a ticket of the main for exactly this: its games with their owners, a thousand at a time. `GET /api/admin/network/office`: `number`, `madeAt`, `copyAt`, `held`, `parts`, `apart`, `unaware`. `POST` with an `action`: `again`, `charge` (let charges go although something is unclear), `send` (a charge that never got an answer), `ours` and `theirs` (an account in `apart`), `close`. Those that touch money or an account wait for the code of the admin (`site/critical.cpp`).

### restore.cpp: the command line

#### `after(config, migrations)`
`ansekai --after-restore`. Reads the folder `restoring` in `ANSEKAI_ROOT_PATH`: `restore.json` with `kind` (`main`, `node` or `move`), `name`, `network` (the id of the network), `copy`, `copyAt`, `out`, `signOut`, `heardAt`, `at` (when somebody began, without it now), and for a main `paper.json`, `paper.json.sig` and `paper.key`. The folder and its files have to be readable for the user of the server. The server becomes its later life (`site_settings.life`). A main without a root key has no paper and keeps the pair it signs with as a member, the machine of before knows it by that. Refuses while anybody else is connected to the database, when the database is of another server or kind, and when `secret.key` isn't the one of the copy. Prints `{"ok": true, "did": [...], "byHand": [...]}` or `{"ok": false, "why": "..."}`. In `byHand` stand `closed` on a main and `players` on a node, with `copyAt` and `days`: whoever was deleted since the copy is there again, and no other server can name them. A node with `signOut` has no session and no key of the network afterwards, `setup_done` is false and `byHand` has `joins`.

#### `gap(config, file, lines)`
`ansekai --gap` on the closed main lists what was made there since the copy, as JSON. On the main of now `ansekai --gap <file>` shows what of it is missing, and `ansekai --gap <file> 1,4` takes over the accounts and games of these lines. Holds, plans and balance are named and done in the admin side. The list also has the lower limits (`limit`, taking one over never raises it) and `accounts`, the ids of everybody who was there before the copy and still is: whoever isn't among them was closed since, `print_closed` names them and deletes nobody.

### billing/catch_up.cpp: the money

Namespace `ansekai::billing::catch_up`.

#### `struct Paid`, `paid_of(transaction)`
A transaction of Paddle as a charge of use: its amount before tax, its months, and since 1.27.0 the number of the charge and of the office, which go along as `custom_data` of each line (`mark_of`). Without them the month is read out of the words of the line (`words_of`, `month_in`). Canceled ones are none.

#### `same_charge(charges, paid)`
The charge a payment names, when its amount fits and it has no payment yet. Without a name the oldest one of that amount.

#### `write_down(database, user_id, paid)`
Marks the charge as paid or adds one, with its months: what is owed is counted month by month, so nobody owes it again. The webhook uses it too, for a payment the main before this one still asked for.

#### `events(database, since)`, `charges(database, since)`
Go through the lists of Paddle page by page. A list that can't be read to its end leaves the part waiting with the words of Paddle. Events are asked for from four days before `since` (`kDelivery`): Paddle tries for three days to tell one, so an old one may have been heard after the copy. An account comes back only when Paddle got its customer after `since` too: one from before that isn't in the copy was closed. When somebody signed up again with the same email meanwhile, that account gets the customer, its subscription and its balance.

#### `held()`, `buying_rests()`, `read(database)`, `let_go(database)`, `send_again(database, charge)`
Whether charges wait, whether checkouts wait for the events, and the end of both.

### deploy/paper.sh

`paper.sh make <restore.json> <highest number>` on the computer of the owner. It checks every field of `restore.json` (it needs `network`, the id of the network), makes a new key, and signs with the root key of `release-keys.sh`. The number is two above the highest one it was told or gave itself, kept in `office-number` beside the root key.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `ANSEKAI_OFFICE_CHECK` | 60 | seconds between two questions |
| `ANSEKAI_OFFICE_FILE` | `/var/lib/ansekai/office.json` | the file beside the database |
| `ANSEKAI_ROOT_KEY` | `/etc/ansekai/root.pub` | the public half of the root key |
| `kSilentPeriods` | 3 | questions a start may miss before another one is believed |
| `kSettlePeriods` | 2 | questions without a charge after a start |
| `kTellAfter` | 10 | questions without enough answers before an alert |
| `kStrangers` | 30 a minute | questions of an address without the key of the network |
| `kStep` | 1,000,000 | how far numbers of new rows jump |
| `kMostBack` | 1000 | games of one node that come back by themselves |

## Things that bite

- `start` runs before the migrations: a query there may only use what every older release has.
- A node that has no `root.pub` can't take a paper. It goes on with the key of the tickets, and its answer is no yes.
- The numbers of an old main and of the main of now are both in `office.papers`: the row with a private key is the own one.
- `may_charge` waits up to six seconds for a member that doesn't answer. Never call it with an open transaction.
