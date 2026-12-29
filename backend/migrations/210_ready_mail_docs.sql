-- Addresses from Ansekai for the mails of games: getting one, testers, the day, what it costs, and the page of the admin
UPDATE docs SET body = replace(body, $old$You connect a mail account you already have in the **Settings** of the game, design the mails on its **Mail** page, and your code or [Kumi](kumi) sends them by their name and in the language of the player. The codes for a forgotten password, a proven email and a changed one go out through the same account.

## Connect an address
$old$,
$new$Take an address from Ansekai or connect a mail account you already have in the **Settings** of the game, design the mails on its **Mail** page, and your code or [Kumi](kumi) sends them by their name and in the language of the player. The codes for a forgotten password, a proven email and a changed one go out from the same address.

## An address from Ansekai

**Settings** of the game, tab **Mail**, **Get an address** gives the game one like `moonfall@ansekai.games`. You need no mail account, no domain and no password. It is there while the admin of the server has turned it on.

| Field | What it is |
| --- | --- |
| Address players see | 3 to 32 letters, digits and single hyphens. Names that sound like support, a team or a brand are closed |
| Sender name | What stands beside the address, up to 60 letters |
| Answers go to | You, one of your testers, or nobody |

A game has one. You can change the name until the first mail went out, from then on it stays with the game: players learn who writes to them. Nobody else gets the name for 90 days after the game is gone.

| | Solo | Studio | Live |
| --- | --- | --- | --- |
| Mails in 24 hours, all games of the account | Only tests | 1,000 | 10,000 |
| Of them for mails of your code | | 750 | 7,500 |

The last quarter is kept for codes, so nobody waits for a password because a newsletter went out. When the rest is used up, the page says so, and mails of your code wait and go out as soon as there is room again. **Need more a day?** asks for a higher number. Tell us what the mails are for, and you get a mail with the answer. The number belongs to the plan you had then or a better one.

1,000 mails cost $0.20 on every plan, tests too. Each mail is taken from what your plan includes and from your balance as it goes out, the page **Costs** shows it. At a limit you set for a month tests stop too, and your code hears `over_limit`. Codes go on.

### Testers

Tests from this address go to you and to people who said yes. **Invite** sends somebody a mail, and one press in it makes them a tester. The same mail and every invitation later has a way to say never again. You can have ten testers, each gets up to five tests a day, and all of them together 100.

### What keeps the address good

Everybody shares one domain, so a mail nobody wanted hurts all games. The server looks at what comes back:

- A mailbox that doesn't exist gets nothing for two weeks. After any other mail that came back, your next ones to that mailbox wait three days, and codes go on.
- A player who calls a mail spam gets no more mails of your code. The codes they ask for still come.
- When too many of your mails come back or are called spam, mails of your code stop and you get a mail about it. Codes go on.

Only a proof that came with a mail from Ansekai or from Google counts here. A player who proved the email over your own mail account does it once more: `verify` gives a new ticket then, and until that `ansekai.mail.send` answers `not_verified`.

Write to players who expect it, and send what your templates promise. A code to an email nobody proved yet goes out plain: without your pictures, your sender name and the name of the game in the subject.

## Connect your own mail account
$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$The first address is the main one, it has the mark **Sends the codes**.$old$, $new$The first address is the main one, it has the mark **Sends the codes**. An address from Ansekai can be it from Studio on.$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$| `false`, `mail_off` | No address is connected, this one has no test that came through, or the plan has no room for it |
$old$,
$new$| `false`, `mail_off` | No address is connected, this one has no test that came through, the plan has no room for it, or the mails of an address from Ansekai are stopped |
| `false`, `over_limit` | The use of this month reached the limit you set. Only for an address from Ansekai, your own costs nothing here |
$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$| Mails that wait, all games of the account | 1000 with Solo, 10,000 with Studio and Live |
$old$,
$new$| Mails that wait, all games of the account | 1000 with Solo, 10,000 with Studio and Live. From an address from Ansekai as many as go out in three days |
$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$There is no limit for a month, your provider decides that.$old$, $new$There is no limit for a month. For your own account your provider decides, for an address from Ansekai it is the day above.$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$| [Mail](mail) addresses in a game | 1 | 5 | 100 |
$old$,
$new$| [Mail](mail) addresses of your own in a game | 1 | 5 | 100 |
| Mails a day from an address from Ansekai | Only tests | 1,000 | 10,000 |
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$| File downloads | $0.08 a GB |
$old$,
$new$| File downloads | $0.08 a GB |
| Mails from an address from Ansekai | $0.20 for 1,000 |
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$| File downloads | What players downloaded |
$old$,
$new$| File downloads | What players downloaded |
| Mails | What went out from an address from Ansekai, tests too |
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$When a limit is reached, what costs stops until the month ends or a limit goes up: plugins, loops, rooms, the Realtime Database, the Cache and file downloads. Sign in and Player Data go on.$old$, $new$When a limit is reached, what costs stops until the month ends or a limit goes up: plugins, loops, rooms, the Realtime Database, the Cache, file downloads and mails of your code from an address from Ansekai. Sign in, Player Data and mails with codes go on.$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$| Game Jams | Jams whose participants$old$, $new$| Mail | Addresses of yours for the mails of games: the check, the switch, what came back, who sends and who needs more |
| Game Jams | Jams whose participants$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$## Pre-registration

With **Pre-registration** on$old$, $new$## Mail

Games can write to their players from addresses of yours, over Amazon SES. `deploy/ses.sh` makes everything for it in your AWS account and prints six lines for the settings file of the main server, see [Configuration](configuration). Until they are there the page only says so.

**Check now** sends two mails to addresses of Amazon that always come back, one as a bounce and one as a complaint. The switch opens once both found their way back, so nobody sends while you wouldn't hear about trouble. The check runs again every day.

| Part | What it shows |
| --- | --- |
| Last 24 hours | How many mails went out, of how many Amazon takes, what came back and what was called spam, and how many a day the plans promise together |
| Who needs more | Developers who asked for more a day, and what for. Give the number they want, another one, or turn it down. They get a mail |
| Who sends | Every developer with an address. Set a number, stop one or let them go on, or take a name away for good |
| Open a mailbox again | For a player whose mailbox came back or who called a mail spam by mistake |

When a lot comes back over all games, codes to new addresses wait first, then mails of code. Codes for players with a proven email go on. When Amazon stops a single developer, the page has the command that lifts it.

## Pre-registration

With **Pre-registration** on$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$Mails are in the language of the site. Every mail has an `X-Ansekai-Mail` header$old$, $new$Addresses of yours for the mails of games go over Amazon SES. These six are for the main server only, `deploy/ses.sh` prints them:

| Setting | Default | What it does |
| --- | --- | --- |
| `ANSEKAI_SES_REGION` | | The region of SES, like `eu-central-1` |
| `ANSEKAI_SES_KEY_ID`, `ANSEKAI_SES_SECRET` | | A key that can only send from the domain and read the queue |
| `ANSEKAI_SES_DOMAIN` | | The domain of the addresses, used for nothing else |
| `ANSEKAI_SES_SET`, `ANSEKAI_SES_QUEUE` | | The configuration set, and the address of the queue that tells what became of a mail |

Mails of the site are in its language. Every mail has an `X-Ansekai-Mail` header$new$) WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$| `false`, `not_verified` | The player never proved the email |
$old$,
$new$| `false`, `not_verified` | The player never proved the email. For an address from Ansekai, not with a mail from there or with Google |
$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$Solo goes on above its credit from what you added$old$, $new$Solo, and a plan you got as a gift, go on above their credit from what you added$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$from what you added and can open rooms in every region.$old$, $new$from what you added. Solo can open rooms in every region with it.$new$) WHERE slug = 'plans-and-billing';
