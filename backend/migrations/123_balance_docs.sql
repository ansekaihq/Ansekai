-- The balance, more regions for Solo, the two stops and the notices in the docs
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('balance', 'Balance and notices', 'Panel', 512, $doc$# Balance and notices

The **Balance** page of the panel holds the money of the account: the credit of the plan and what you added.

| | Comes from | Lasts | Spent |
| --- | --- | --- | --- |
| Plan credit | The plan, every month: $2 on Solo, $20 on Studio, $75 on Live | Until the month ends | First |
| Added | What you paid ahead through Paddle | Never expires | After the plan credit |

On Studio and Live the card pays what both don't cover, every week, up to the overage limits of the account and its games. Solo has no card: above its credit it goes on from what you added, at the same prices, and stops once that is spent.

## Adding

Type any amount from $5 to $10,000 or pick $10, $25 or $50, accept the terms and pay in the window of Paddle. Paddle handles the taxes and sends the invoice, the card never reaches Ansekai. The balance shows the payment within seconds.

A refund or a chargeback takes the amount back off the balance.

## Every region on Solo

Solo picks one region for its rooms. The **Every region** switch under **Room regions** of a game opens rooms in all of them, paid from the balance:

- The first region you picked and the region the game lives in stay on the plan.
- Use on the servers of the other regions counts at a multiplier: 2× with two regions, a tenth more for each region after that, 3× at most.

| Regions | 2 | 3 | 5 | 10 | 12 and more |
| --- | --- | --- | --- | --- | --- |
| Multiplier | 2.0× | 2.1× | 2.3× | 2.8× | 3.0× |

- Each region gets the rooms of the plan, five on Solo.
- The switch needs more balance than where more regions stop.

## Stops

Solo stops smoothly before the balance is gone, with two amounts you set on the Balance page:

| Stop | Default | At least | Then |
| --- | --- | --- | --- |
| More regions | $2.00 | $1.00 | New rooms open only in the free regions, rooms in the others end by themselves. They open again once you add balance. |
| The game | $0.50 | $0.50 | Nothing new starts: no new rooms, loops or plugin runs above the credit. Rooms and loops that run end by themselves, paid from what is left, and stop only when it reaches zero. |

More regions always stop at the same amount as the game or before it.

## Notices

Each notice goes by email, to Telegram, to both or nowhere, as you pick on the Balance page:

| Notice | When |
| --- | --- |
| Balance runs low | What you added drops to an amount you pick, $5 by default |
| Spending speeds up | An hour costs more than a number of times the usual hour of the week, 3× by default |
| Balance added | A payment reached the balance |
| More regions stop | Solo reached where more regions stop |
| The game stops | Solo holds the game back for lack of balance |

A notice comes once and again only after it cleared, like a balance that went up again.

**Telegram** is linked on the **Account** page: **Link Telegram** opens the bot of the site with a code that lives ten minutes, press **Start** there. Send `/stop` to the bot or press **Unlink** on the Account page to end it. The bot is the one the admin set for alerts, a server without one shows no Telegram.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

UPDATE docs SET body = body || E'\n\n## Balance\n\nThe credit of the plan comes every month, what you add never expires, and both are spent before the card. Solo goes on above its credit from what you added and can open rooms in every region. See [Balance and notices](balance).\n'
WHERE slug = 'plans-and-billing' AND body NOT LIKE '%(balance)%';
