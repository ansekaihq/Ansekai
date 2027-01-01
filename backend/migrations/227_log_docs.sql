-- Taking back a mistake with the log of changes, its settings, and the links accounts came with
UPDATE docs SET body = replace(body, $old$| Users | Every account with its games. Hold an account for a while or for good, give it a plan |
$old$,
$new$| Users | Every account with its games and the link it came with. Hold an account for a while or for good, give it a plan |
$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$## Use on the servers

$old$,
$new$## Taking back a mistake

The main server keeps a log of what changes in its accounts, plans, payments and settings, seven days back. When somebody deleted or changed the wrong rows in the database, they come back one by one, and everything that happened since stays. It works only on the main server itself, as root. No page of the admin side can do it.

```sh
/opt/ansekai/src/Ansekai/backend/build/ansekai --undo users
/opt/ansekai/src/Ansekai/backend/build/ansekai --undo users "2026-12-31 14:05:00" "2026-12-31 14:06:00"
```

The first one lists what happened to a table lately, with the times in UTC. The second one shows what went or changed between two moments and asks before it does anything. Of many rows that went or changed in one go it shows the first 50 and counts the others. What happened apart from them is always there: somebody who bought a plan in that minute is among those, and a yes takes that back too. Without the second moment it goes up to now, and `--key` with an id or an email takes only the rows with it. `ansekai --undo` alone lists the tables.

- A row that is gone comes back as it was when it went. A row that changed goes back only where nobody changed it again since. New rows stay.
- When accounts went, their games, subscriptions and the rest went with them. After it brought the accounts back it lists those tables and the order to take them back in.
- An account that went alone stays away unless you name it with `--key`: most of the time its owner closed it. A game its owner deleted never comes back.
- Payments come back only after you typed the name of their table, and only rows that are gone. A charge that was never paid stays away, the server makes a new one from what was used.
- Passwords, the second step and the mark of an admin never go back to what they were. Somebody who lost the mark by a mistake gets it from you.
- What lets somebody in isn't in the log at all: sessions, codes, deploy keys and the permissions of programs. Whoever comes back signs in again.
- What is inside a game isn't in it either. Players, saves and files come only out of a backup.

After you deleted an account because its owner asked for it, run `ansekai --forget` with the id of the account. The log forgets it at once and nobody brings it back.

The log takes 1 GB of the disk at most and turns itself off when the disk gets short, the admins get an alert then. Every night it is compared with the tables, a difference is an alert too. When it was off or lost something in the time you look at, the command says so. See [Configuration](configuration#log-of-changes) for its settings.

## Where accounts come from

Put `?from=` and a short name behind any address of your site, like `https://play.example.com/?from=news`, and give each place its own: a post, a video, a stream. Who opens the link and makes an account, with a password or with Google, has that name. **Users** shows it on the account and counts the accounts of each link, a press on one lists them.

A name has 1 to 32 letters from a to z, digits and minus. Anything else is no name and is ignored. Only the admin sees it, and nothing is kept in the browser: whoever comes back another day without the link has no name.

## Use on the servers

$new$), updated_at = now() WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$The admins get an alert when the plans of the accounts here give more than this and it runs out |

$old$,
$new$The admins get an alert when the plans of the accounts here give more than this and it runs out |

## Log of changes

The main server keeps what changed in accounts, plans, payments and settings for seven days, to take back a mistake, see [The admin side](admin-side#taking-back-a-mistake). Other servers of a network have none.

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANSEKAI_LOG_MEGABYTES` | `1024` | Megabytes of the disk it takes at most. The oldest changes go first when there are too many. `0` keeps no log |
| `ANSEKAI_LOG_SPARE_MEGABYTES` | `2048` | Megabytes of the disk that stay free. With less it turns itself off and gives back what it has, and it begins again once there is room |

$new$), updated_at = now() WHERE slug = 'configuration';
