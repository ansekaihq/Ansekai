# backend-mail: module index

## What this module is

Ansekai is a game backend platform: developers make games on it and manage them in a website called the panel. This module sends the emails of that platform: sign-in codes, welcome mails, security notices, plan changes, alerts for admins. The mails of a game to its players are another module, [backend-game-mail](../backend-game-mail/README.md): they go out through the mail accounts of the developer, or from an address of ours over Amazon SES.

The module is small: two files, `backend/include/ansekai/mail/mail.hpp` (the public header) and `backend/src/mail/mail.cpp` (all the code).

The one idea to remember: **a request never talks to the mail server.** Code that wants a mail calls `mail::send`. That only writes one row into the database table `mail_outbox`. Four background threads (started by `mail::run`) take waiting rows, codes first, build the email, and send it over SMTP (the standard mail protocol) with libcurl. With nothing to do they look again every 3 seconds. If sending fails, the row stays and is tried again later with longer waits. After one day it is given up. A restart loses nothing because the queue is in the database.

## Where it sits in the system

Words: "main" is the central Ansekai server that owns the main database and the panel. A "template" is a kind of mail (for example `welcome`).

```
callers: auth, games, billing, usage, site (pre-registrations, alerts, plan requests, users, notify)
         jams (gifts, the end of a jam), game_mail (testers, limits, stopped mails)
        |  mail::send / mail::send_to_user
        v
   table mail_outbox  (database)
        ^
        |  claim + update, at least every 3 s
   4 senders of mail::run (started in src/main.cpp)
        |  libcurl
        v
   SMTP server (set in core::Config)
```

- Who calls it: `src/main.cpp` (`configure`, `run`), `src/auth/codes.cpp` (`enabled`, `send`), `src/auth/routes.cpp` (`send`, `send_to_user`, `client_address`), `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/billing/billing.cpp`, `src/site/pre_registrations.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp`, `src/jams/jams.cpp`, `src/jams/gifts.cpp`, `src/game_mail/routes.cpp` (tells an owner that a mail account of a game changed), `src/game_mail/testers.cpp`, `src/game_mail/post_routes.cpp`, `src/game_mail/post.cpp` (and `src/site/alerts.cpp`, `src/site/notify.cpp` per the part file; checked by grep).
- What it calls: `core::Config` (SMTP settings), `db::Database` and `db::thread_connection()`, `site::settings()` (site language and public URL source), `auth::random_token` and `auth::codes::kSignUp`, libcurl.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/mail/mail.hpp` | The template name constants and the public functions `configure`, `enabled`, `send`, `send_to_user`, `client_address`, `run` | [part-1.md](part-1.md#files), constants: [namespace templates](part-1.md#namespace-templates-constants) |
| `backend/src/mail/mail.cpp` | Text per template (`content_of`), HTML and plain text, MIME packaging, SMTP delivery, the queue loop | [part-1.md](part-1.md#struct-content), [send_waiting](part-1.md#bool-send_waitingdatabase-database-const-config-config-bool-oldest), [run](part-1.md#ansekaimailrun) |
| `backend/migrations/047_mail_outbox.sql` | The table `mail_outbox` and the index `mail_outbox_waiting`; `166_codes_and_mail_order.sql` adds `priority` and `expires_at` and makes the index again | [settings table](part-1.md#settings-constants-and-limits) |
| `backend/mail/logo.png` | Optional logo shown inside the HTML mail | [picture](part-1.md#const-stdstring-pictureconst-stdstring-name) |

Other docs: [ARCHITECTURE.md](../../../backend/src/mail/ARCHITECTURE.md) (how the parts work together), [part-1.md](part-1.md) (every function in detail), [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it).

## Key concepts

- Outbox: a database table used as a queue. `send` inserts; the sender threads send.
- Priority: codes of accounts go first (0), then what a sign up waits for (1), then the rest (2).
- Claim: a sender moves `next_at` of the rows it takes 5 minutes ahead, the others skip them.
- Expiry: a code that ran out isn't sent any more (`expires_at`).
- Template: a name from `mail::templates`. `content_of` turns name plus values into subject and text, in English or Turkish.
- Values: a small JSON object that fills a template (code, time, game name...).
- Content: the struct that holds the mail before it becomes HTML or text.
- Retry: the wait after a failure is `min(2^min(attempts,8), 180)` minutes.
- Give up: unsent rows older than 1 day and codes that ran out are deleted; sent rows are kept 30 days.
- Mail off: while `smtp_host` is empty, `send` only logs and drops the mail.
- Header safety: `header_text` strips line breaks, `escape` protects HTML, `greeting_name` filters the display name.

## Reading order for a newcomer

1. This page, then the first sections of [part-1.md](part-1.md) ("What this part is", "How it works from start to finish").
2. `mail.hpp`: templates and the six public functions.
3. `send`, `send_to_user`, then `send_waiting`, `send_all` and `run` in `mail.cpp`: the queue.
4. `content_of`, then `html_of`, `message_of`, `deliver`: the mail itself.
5. [ARCHITECTURE.md](../../../backend/src/mail/ARCHITECTURE.md) for failures, security and the "how to add" recipes.
