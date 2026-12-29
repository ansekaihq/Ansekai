-- Plans made by the admin, the prices of Paddle out of the env file, and the codes that open the admin side and confirm what does harm there
UPDATE docs SET body = replace(body, $old$The admin side manages the server itself. Its address is secret: the setup shows it once, anyone who isn't the signed in admin gets a 404 there.
$old$,
$new$The admin side manages the server itself. Its address is secret: the setup shows it once, anyone who isn't the signed in admin gets a 404 there. The signed in admin opens it with a password and two codes, see [Opening it](#opening-it).
$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$| Setup | What the setup asked: the language, who may open the site, the landing page, the name and the region of this server |
$old$,
$new$| Setup | What the setup asked: the language, who may open the site, the landing page, the name and the region of this server. Also the email and the second step of the admin, the alerts, payments and who sells |
$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$| Users | Every account with its games. Hold an account for a while or for good, give it a plan |
$old$,
$new$| Users | Every account with its games. Hold an account for a while or for good, give it a plan |
| Plans | The plans of this server: their prices, their limits and the codes of Paddle they are sold with, see [Plans](#plans) |
$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$## Game jams

The page **Game Jams** of the admin side$old$, $new$## Opening it

Being signed in isn't enough for the admin side. It asks for three things:

1. The password of the admin.
2. The code of the authenticator app. An admin without one sets it up first, and sees nothing else of the admin side until then.
3. A code by mail. It works for ten minutes and once.

Then it stays open for eight hours, only in this browser. Who signed in with the password and the app less than ten minutes ago gives only the code of the mail. **Lock** in the menu closes it at once, and so do signing out, a new password and a new email. When the eight hours end while a page is open, the same question comes over the page, and what you typed there stays.

An admin that has no email yet gets in with the password and the app, and adds one on **Setup** first: the changes below wait until there is one. An admin that moves its email gives the password and a code of the app.

### What asks again

A change that does harm in the wrong hands asks for all three once more. The mail says in words what the change does, its code opens this one change and nothing else. After it every admin with an email gets a mail with the same words.

| Page | What asks |
| --- | --- |
| Site | Signing in, new accounts, pre-registration, and the unlimited plan for everyone |
| Setup | Saving the card about this server, with who may open the site. Where alerts go, who sells, payments on or off and which account of Paddle runs, turning the second step off, and new recovery codes |
| Network | Adding a server and taking one out, ending an update early, new keys, how servers call each other, a rollout, the login of ScyllaDB, and letting code run again that was stopped after a crash |
| Users, Plan requests | A hold and its end, giving a plan and ending one |
| Plans | A new plan, limits, a price, codes of Paddle, selling and deleting |
| Mail | The switch, more mails a day for somebody, stopping them or letting them go on, taking a name away |
| Game Jams | Saving and deleting a jam, and a gift |
| Docs | Deleting a page |

Looking at something, texts, pictures, incidents and tests ask for nothing.

Ten wrong passwords or codes in 15 minutes close these questions until the 15 minutes are over. Signing in goes on, and every admin gets a mail about it. An admin gets five of these codes by mail in ten minutes at most.

### When no mail arrives

The server can print a code. Ask for one on the admin side first, then run this as root on the main server:

```sh
/opt/ansekai/src/Ansekai/backend/build/ansekai --admin-code
```

It shows what the code is for and who asked, and prints a new one. The code of the mail stops working then. Without a mail server the log of the server shows each code.

Who lost the phone signs in with a recovery code, opens the admin side with the code by mail within ten minutes, and turns the second step off with another recovery code.

## Plans

A new server starts with Solo, Studio and Live. The page **Plans** makes others and says what each one costs. A site has eight plans at most, and the cards of the landing and of the panel write themselves from the plans that are sold. Solo is the free one, it is always there and its limits stay.

**New plan** starts as a copy of another one. Pick a name, a price a month from $1 to $10,000 and the limits. The short name is for the server, it never changes and no later plan gets it. **On sale** is off until you turn it on, before you save it or any time later. **Save** asks for the password and the codes once, however much you changed.

| What | When it can change |
| --- | --- |
| Name, notes and the label **Most popular** | Always, and nothing asks for a code. Only the name of Solo is fixed |
| Limits and price | Until somebody had the plan. Solo, Studio and Live count as had |
| Codes of Paddle | Always |
| **On sale** | Always. Selling asks for the codes, stopping doesn't |
| **Free trial** | Always, and nothing asks for a code |

To sell other limits or another price, copy the plan, sell the copy and stop the old one. Nobody loses anything that way: whoever has a plan keeps its limits.

**Stop selling** means that nobody new can buy the plan. Whoever has it keeps it, subscriptions go on at their price, and you can still give it to somebody on **Users**.

**Delete** takes a plan away for good. It has to be stopped and nobody may have it any more: no account, no subscription, no gift that runs or waits, and no open request. The page names who still has it. A plan that had a price of Paddle can go a day after it was sold last, a checkout that stood open may still end until then.

### Codes of Paddle

Each paid plan has its own prices in Paddle. Copy their codes, they begin with `pri_`, into the plan: one for a month and one for a year, for the sandbox and for production. A plan without a code in the environment that runs can't be bought there.

- The server asks Paddle about every code before it is kept. The price has to be active, renew every month or every year like its place, and be in US dollars.
- In production the price of the month has to cost what the plan says. The page shows what Paddle takes, and while nobody had the plan you can take that amount over.
- A price with a free trial wants a second one beside it, without the trial and for the same amount. An account that had a subscription before gets that one.
- A code belongs to its plan and its place for good. For another plan make another price in Paddle.
- A code you replace isn't sold any more. The subscriptions on it go on and keep what they pay.

The keys of Paddle stay in the settings file of the server, see [Configuration](configuration#payments). **Payments** on the page **Setup** turns payments on and picks the sandbox or production.

Make a plan once every server of the network runs this version: an older one gives accounts with a plan of yours the limits of Live.

## Game jams

The page **Game Jams** of the admin side$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$| A plan | Studio or Live for 1 to 24 months, without a payment.$old$, $new$| A plan | Studio, Live or another paid plan for 1 to 24 months, without a payment.$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$An account has one plan, every game of it shares what the plan gives.
$old$,
$new$An account has one plan, every game of it shares what the plan gives. A new server starts with these three:
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$**Cloud saves** are Player Data, the Realtime Database, files and the cache on disk of every game together.
$old$,
$new$**Cloud saves** are Player Data, the Realtime Database, files and the cache on disk of every game together.

## Other plans

The admin of a server can sell other plans beside these or in place of Studio and Live. The page **Plans** of the panel shows the ones you can take, with everything they give, and the other pages here name the three from the table.

The limits of the plan you have never change, and neither does its price. When a server wants to sell something else, it makes a new plan. A plan that **isn't sold any more** stays yours: a subscription goes on and pays what it paid. Nobody new can take it, so after you leave it you can't go back to it by yourself.
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$The admin signs in with its name and has no email, so it needs no code. Google sign in needs no code either, Google already checked the email.
$old$,
$new$The admin signs in with the password and the code of an authenticator app instead, and gets a code by mail to open the admin side, see [The admin side](admin-side#opening-it). Google sign in needs no code, Google already checked the email.
$new$) WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$The log of the server shows each code then, so whoever runs it can still sign in, and nobody else can until a mail server is set.
$old$,
$new$The log of the server shows each code then, so whoever runs it can still sign in, and nobody else can until a mail server is set. When the mail server is set and a code of the admin side doesn't arrive, `ansekai --admin-code` prints a new one on the server. Run it as root, it reads the settings file.
$new$) WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$## Google sign in for the panel
$old$,
$new$## Payments

Plans are sold through Paddle. Payments stay off while the key of the environment that runs is empty, the admin gives plans by hand then. The sandbox and production are two accounts, both stay here and the admin side switches between them.

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANSEKAI_PADDLE_ENVIRONMENT` | `sandbox` | `sandbox` or `production`, it runs until the admin picks one |
| `ANSEKAI_PADDLE_SANDBOX_API_KEY`, `ANSEKAI_PADDLE_PRODUCTION_API_KEY` | | The API key of each account |
| `ANSEKAI_PADDLE_SANDBOX_WEBHOOK_SECRET`, `ANSEKAI_PADDLE_PRODUCTION_WEBHOOK_SECRET` | | The secret of its webhook, it leads to `ANSEKAI_PUBLIC_URL` with `/api/billing/paddle` |
| `ANSEKAI_PADDLE_SANDBOX_CLIENT_TOKEN`, `ANSEKAI_PADDLE_PRODUCTION_CLIENT_TOKEN` | | The token for the checkout in the browser |
| `ANSEKAI_PADDLE_SANDBOX_USAGE_PRODUCT`, `ANSEKAI_PADDLE_PRODUCTION_USAGE_PRODUCT` | | The product that use above a plan is charged under |

What the plans cost isn't here: the admin types the codes of the prices on the page **Plans**, see [The admin side](admin-side#codes-of-paddle).

Until 1.25.0 the prices stood here too, in the lines that end with `_PRICES`. The first start of a newer server takes them into its database, once for each environment, and says so in the log. After that nothing reads these lines, delete them. A line it can't use is left out, and the log names it.

## Google sign in for the panel
$new$) WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$It asks for the admin account and the region, and shows the address of the admin side at the end. Keep it.
$old$,
$new$It asks for the admin account and the region, and shows the address of the admin side at the end. Keep it. The first time you open the admin side it asks you to set up an authenticator app, see [Opening it](admin-side#opening-it).
$new$) WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$| Plan credit | The plan, every month: $2 on Solo, $20 on Studio, $75 on Live | Until the month ends | First |
$old$,
$new$| Plan credit | The plan, every month: $2 on Solo, $20 on Studio, $75 on Live. The page **Plans** has it for every other plan | Until the month ends | First |
$new$) WHERE slug = 'balance';

UPDATE docs SET body = replace(body, $old$On Studio and Live the card pays what both don't cover, every week, up to the overage limits of the account and its games.$old$, $new$On a plan you pay for, the card pays what both don't cover, every week, up to the overage limits of the account and its games.$new$) WHERE slug = 'balance';

UPDATE docs SET body = replace(body, $old$| Mails of your code in a minute | 10 for all games of a Solo account, 60 for each game with Studio and Live |
$old$,
$new$| Mails of your code in a minute | 10 for all games of a Solo account, 60 for each game with every other plan |
$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$| Mails that wait, all games of the account | 1000 with Solo, 10,000 with Studio and Live.$old$, $new$| Mails that wait, all games of the account | 1000 with Solo, 10,000 with every other plan.$new$) WHERE slug = 'mail';

UPDATE docs SET body = replace(body, $old$A new plan is sent to the nodes that hold games of the account.
$old$,
$new$A new plan is sent to the nodes that hold games of the account. When it is a plan the admin made, its limits go along, so the node knows them before it lets the account use them.
$new$) WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$The payment page lives only in the frontend until a payment provider is connected, nothing typed in it leaves the browser. A cheaper plan changes at once when the games fit. The admin gives any plan from the Users tab without paying.
$old$,
$new$The card is typed into the window of Paddle and never reaches Ansekai. A cheaper plan changes at once when the games fit. The admin gives any plan from the Users tab without paying. Which plans there are and what they cost stands in the database of the main, the admin changes it on the page [Plans](admin-side#plans).
$new$) WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$A name that is taken never joins without the secret of its member otherwise.
$old$,
$new$A name that is taken never joins without the secret of its member otherwise.
- **Being signed in as the admin isn't enough for the big changes.** Adding a server, taking one out, new keys, the way members call each other and the login of ScyllaDB ask for the password, a code of the app and a code by mail each time, see [The admin side](admin-side#what-asks-again).
$new$) WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$](mail#connect-an-address)$old$, $new$](mail#an-address-from-ansekai)$new$) WHERE slug = 'errors';

UPDATE docs SET body = replace(body, $old$Solo goes up to 8, Studio to 32, Live to 128.$old$,
$new$The plan sets the limit: 8 with Solo, 32 with Studio and 128 with Live.$new$) WHERE slug = 'rooms';
