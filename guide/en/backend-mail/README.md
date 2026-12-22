# backend-mail: module index

## What this module is

Ansekai is a game backend platform: developers make games on it and manage them in a website called the panel. This module sends the emails of that platform: sign-in codes, welcome mails, security notices, plan changes, alerts for admins.

The module is small: two files, `backend/include/ansekai/mail/mail.hpp` (the public header) and `backend/src/mail/mail.cpp` (all the code).

The one idea to remember: **a request never talks to the mail server.** Code that wants a mail calls `mail::send`. That only writes one row into the database table `mail_outbox`. A background thread (`mail::run`) wakes every 3 seconds, takes waiting rows, builds the email, and sends it over SMTP (the standard mail protocol) with libcurl. If sending fails, the row stays and is tried again later with longer waits. After one day it is given up. A restart loses nothing because the queue is in the database.

## Where it sits in the system

Words: "main" is the central Ansekai server that owns the main database and the panel. A "template" is a kind of mail (for example `welcome`).

```
callers: auth, games, billing, usage, site (pre-registrations, alerts, plan requests, users, notify)
        |  mail::send / mail::send_to_user
        v
   table mail_outbox  (database)
        ^
        |  read + update every 3 s
   mail::run thread (started in src/main.cpp)
        |  libcurl
        v
   SMTP server (set in core::Config)
```

- Who calls it: `src/main.cpp` (`configure`, `run`), `src/auth/codes.cpp` (`enabled`, `send`), `src/auth/routes.cpp` (`send`, `send_to_user`, `client_address`), `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/billing/billing.cpp`, `src/site/pre_registrations.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp` (and `src/site/alerts.cpp`, `src/site/notify.cpp` per the part file; checked by grep).
- What it calls: `core::Config` (SMTP settings), `db::Database` and `db::thread_connection()`, `site::settings()` (site language and public URL source), `auth::random_token` and `auth::codes::kSignUp`, libcurl.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/mail/mail.hpp` | The template name constants and the public functions `configure`, `enabled`, `send`, `send_to_user`, `client_address`, `run` | [part-1.md](part-1.md#files), constants: [namespace templates](part-1.md#namespace-templates-constants) |
| `backend/src/mail/mail.cpp` | Text per template (`content_of`), HTML and plain text, MIME packaging, SMTP delivery, the queue loop | [part-1.md](part-1.md#struct-content), [send_waiting](part-1.md#void-send_waitingdatabase-database-const-config-config), [run](part-1.md#ansekaimailrun) |
| `backend/migrations/047_mail_outbox.sql` | The table `mail_outbox` and the index `mail_outbox_waiting` | [settings table](part-1.md#settings-constants-and-limits) |
| `backend/mail/logo.png` | Optional logo shown inside the HTML mail | [picture](part-1.md#const-stdstring-pictureconst-stdstring-name) |

Other docs: [ARCHITECTURE.md](../../../backend/src/mail/ARCHITECTURE.md) (how the parts work together), [part-1.md](part-1.md) (every function in detail), [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it).

## Key concepts

- Outbox: a database table used as a queue. `send` inserts; the thread sends.
- Template: a name from `mail::templates`. `content_of` turns name plus values into subject and text, in English or Turkish.
- Values: a small JSON object that fills a template (code, time, game name...).
- Content: the struct that holds the mail before it becomes HTML or text.
- Retry: the wait after a failure is `min(2^min(attempts,8), 180)` minutes.
- Give up: unsent rows older than 1 day are deleted; sent rows are kept 30 days.
- Mail off: while `smtp_host` is empty, `send` only logs and drops the mail.
- Header safety: `header_text` strips line breaks, `escape` protects HTML, `greeting_name` filters the display name.

## Reading order for a newcomer

1. This page, then the first sections of [part-1.md](part-1.md) ("What this part is", "How it works from start to finish").
2. `mail.hpp` (62 lines): templates and the six public functions.
3. `send`, `send_to_user`, then `send_waiting` and `run` in `mail.cpp`: the queue.
4. `content_of`, then `html_of`, `message_of`, `deliver`: the mail itself.
5. [ARCHITECTURE.md](../../../backend/src/mail/ARCHITECTURE.md) for failures, security and the "how to add" recipes.
