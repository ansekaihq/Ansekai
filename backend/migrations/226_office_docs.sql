-- A main that comes back out of a copy: which machine is the main, what it catches up on, and the card of the Network page
UPDATE docs SET body = replace(body, $old$## Copies on other servers
$old$, $new$## Which machine is the main

A main whose machine is gone for good comes back out of a copy on another one, under the same name. The network tells the two apart by a **number**: 1 as long as no main ever came back out of a copy, and higher each time one does. A higher number needs a paper that is signed with the root key, which is on the computer of the owner and on no server. Every server keeps the paper with the highest number and takes orders only from the main in it.

- **A main asks the others** before it opens a port, once a minute and before each charge. When one of them knows a higher number it closes: it answers with `503` and does nothing else. So a machine that wakes up later charges nobody, mails nobody and gives no order.
- **A main that hears nobody** goes on with the site. It charges no card until more than half of the other servers answered, and the admins hear it after ten minutes. A server on its own has nobody to ask.
- **Two machines with a copy of one disk**, like a snapshot that was started beside the running main, are noticed by the others: neither of them charges anybody.

Before it charges again, a main that came back asks Paddle for everything that was paid since the copy, and the other servers for the games and accounts they hold. Nobody pays a week twice. Who paid or has a game on another server comes back without the password, a mail makes a new one. What only the old machine had is on its disk alone: the games of the main itself, their players, and accounts without a payment or a game elsewhere. So keep that machine switched off for a while before you delete it, the README of the `deploy` folder says how to take over what is missing.

The API key of Paddle needs the permission to read events for this.

## Copies on other servers
$new$), updated_at = now() WHERE slug = 'cluster' AND body NOT LIKE '%## Which machine is the main%';

UPDATE docs SET body = replace(body, $old$
## Use on the servers
$old$, $new$
## After the restore

A main that came back out of a copy, or one an older backup was put under, shows the card **After the restore** on **Network**. Each line is something it looks up by itself: the events and charges of Paddle, and the games and accounts of every other server. **Nothing is charged** until all of it is done.

- **Known in two ways** lists accounts another server knows in another way than the copy: held, with a lower limit, or with a plan somebody gave them since. Pick which side is right. Until then no server hears of the account and nothing of it is charged.
- **A payment that can't be told apart** keeps charges back. Look at it in Paddle, then press **Charge again now**.
- **Got no answer from Paddle before** is a charge the old machine sent in its last moment. It isn't sent again by itself. Press **Charge it again** when that machine is off for good.
- **A server doesn't answer**: the rest goes on without it, but games that were made since the copy come back only once every server said what it holds. Take out one that is gone for good.
- **A server joined after the copy**: it is no member here and gets no keys by itself. Make a new code and let it join again.
- **Older than the copy and not in it** is a game that was taken away here before the copy was made, like with an account you deleted for its owner. It stays away. What you deleted after the copy is there again, delete it once more.

## Use on the servers
$new$), updated_at = now() WHERE slug = 'admin-side' AND body NOT LIKE '%## After the restore%';

UPDATE docs SET body = replace(body, $old$letting code run again that was stopped after a crash, and deciding about use that waits |
$old$, $new$letting code run again that was stopped after a crash, deciding about use that waits, and about charges and accounts after a restore |
$new$), updated_at = now() WHERE slug = 'admin-side';
