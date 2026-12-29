# Architecture of the mail module

Files: `backend/include/ansekai/mail/mail.hpp`, `backend/src/mail/mail.cpp`, table `mail_outbox` (`backend/migrations/047_mail_outbox.sql`, `166_codes_and_mail_order.sql`). Per-function detail: [guide part-1](../../../guide/en/backend-mail/part-1.md). Index: [README](../../../guide/en/backend-mail/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Terms: Ansekai is the game backend platform; "main" is its central server (main database and panel); a "template" is a kind of mail. The mails of games to their players are another module with an own queue, own threads and the mail accounts of developers: [game_mail](../game_mail/ARCHITECTURE.md). It calls this one for mails of the site only: a mail account of a game changed (`security_changed` with `mail_account`), somebody is asked to get test mails (`tester_invited`), a request for more mails a day (`mail_limit_requested`, `mail_limit_decided`), and mails from an address of ours that are stopped (`ready_mail_stopped`).

## 1. The parts and how they talk

```
 request threads                         mail thread (jthread in main.cpp)
 ---------------                         --------------------------------
 mail::send / send_to_user               mail::run  (deletes old rows once a minute)
     |  INSERT + priority                    |  4 threads of send_all, each reads current()
     v                                       v
 [ mail_outbox ] <--- claim 5 / UPDATE --- send_waiting
                                             |- content_of  (text per template, en/tr)
                                             |- message_of  (headers + MIME)
                                             |    |- html_of, plain_of, attachment/picture
                                             '- deliver     (libcurl SMTP)
```

Layers inside `mail.cpp`: (1) content (`content_of`), (2) rendering (`html_of`, `plain_of`), (3) MIME (`message_of`, `attachment`, `picture`, `base64`, `wrapped`, `header_text`, `mailbox_header`, `address_of`), (4) delivery and queue (`priority_of`, `deliver`, `read_upload`, `send_waiting`, `send_all`, `run`). Public API is the header only; everything else is in an anonymous namespace.

## 2. Main data flows

Sending (request side):
```
caller -> send(db, to, template, values)
            |- no '@' in to          -> return, nothing
            |- enabled() is false    -> log "mail off ...", mail dropped
            '- INSERT mail_outbox (to_address, template, language = site::settings()->language, values,
                 priority 0 codes of accounts, 1 sign ups, 2 the rest; expires_at of a code = now() + minutes)
               DB error -> logged only ("couldn't wait"), never thrown
send_to_user: SELECT email, display_name by id -> no email: return -> add "name" -> send
```

Queue round (thread side):
```
send_all (4 threads): again at once while mails wait, else after 3 s
send_waiting:
  UPDATE next_at = now() + 5 min (the claim) of at most 5 rows (kBatch), FOR UPDATE SKIP LOCKED
    WHERE sent_at IS NULL AND next_at <= now() AND not expired
    ORDER BY priority, id   (every 4th batch: ORDER BY id)
  per row: parse values (bad JSON -> {}) -> content_of -> message_of -> deliver
     ok     -> sent_at=now(), attempts+1, last_error=NULL
     fail   -> attempts+1, last_error=curl text, next_at=now()+min(2^min(attempts,8),180) min
run, once a minute:
  DELETE sent > 30 days ago, unsent > 1 day old, or a code that ran out
```

## 3. State and where it lives

| State | Where | Life |
|---|---|---|
| The queue and its history | table `mail_outbox` (columns id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at, priority, expires_at; partial index `mail_outbox_waiting` on `(priority, id)` where unsent) | database, survives restarts |
| SMTP settings | global `server` (`std::optional<core::Config>`) | memory, set by `configure` |
| Logo bytes | static map in `picture`, read once from `ANSEKAI_SOURCE_DIR "/mail/logo.png"` | memory until exit; edit needs restart |
| Mail text | built on the fly | never stored (only template, language, values are) |

## 4. Threads and locks

- `run` (a `std::jthread` in `src/main.cpp`) starts `kSenders` (4) threads of `send_all` and cleans the table itself. Each thread uses its own connection `db::thread_connection()`.
- Request threads call `send` with their own database object. They never block on SMTP.
- `mutex` guards `server` (`configure` writes, `current` reads a copy). `picture` has its own mutex for its map. `run` and `send_all` also hold a local mutex only for `condition_variable_any::wait_for`.
- A sender delivers its mails one by one, so a slow server delays its batch (timeout `kTimeoutSeconds` = 20 s per mail) and not the other three.
- Two senders never take the same row: the claim uses `FOR UPDATE SKIP LOCKED` and moves `next_at` `kClaimMinutes` ahead, also between two servers on one database.

## 5. How it fails and recovers

- SMTP down or refusing: row stays, `last_error` set, retry with growing delay (2, 4, 8 ... capped at 180 minutes), dropped after 1 day.
- Process restart: nothing lost, rows are in the database. What a sender had claimed goes out after the claim ends (5 minutes).
- A code that ran out before it could be sent isn't sent, and is deleted within a minute.
- Mail off (`smtp_host` empty): `send` drops the mail and only logs; old rows wait but `run` skips rounds. Mails dropped while off are not queued for later.
- DB error in `send`: logged, swallowed (a mail must not break the action it reports). In `send_to_user` the user lookup is outside the try, so its error reaches the caller.
- Error thrown inside `send_waiting` (for example wrong JSON type in `values` read by `value("minutes", 10)`): caught in `send_all` and printed as `mail failed: ...`; the rows of that batch are free again when their claim ends.
- Shutdown: the loops run as long as the process, `main.cpp` ends it with `std::_Exit`. What wasn't sent waits in the table.

## 6. Security boundaries

- Trusts: the caller for the `to` address (only checks it has `@`; (unclear: no line-break strip in `send`)), the caller for `notice` and `alert` texts (not translated), `request.peer` for `client_address` (the server sets it; forwarding headers are not read here).
- Checks: `header_text` replaces `\r` and `\n` so a subject cannot add headers; `escape` HTML-escapes all dynamic text; `greeting_name` keeps names to 32 bytes of letters of any alphabet, digits, space, `-`, `'`, `_`, without signs, pictures and marks that turn text around; STARTTLS mode requires TLS (`CURLUSESSL_ALL`, no silent fallback); `values` is parsed without exceptions.
- The mail about a plan request names the account, not the words its owner typed. So does the one about a request for more mails a day.
- `admin_code` and `admin_done` name what a critical action does. The words come ready from `site/critical.cpp`, with texts of the request in quotes on one line; the code stands below them, the account, the address and the time.
- `tester_invited` goes to somebody who may have no account here and asked for nothing. No word in it is of the developer, not even the name of the game, and it shows only a part of the developer's email (`account`). Its footer says why it came (`Content::why`).
- SMTP password lives in `core::Config`, only used when `smtp_username` is not empty.

## 7. Performance limits

`kRound` 3 s, `kSenders` 4, `kBatch` 5 per claim, `kClaimMinutes` 5, `kOldestEvery` 4, `kTimeoutSeconds` 20, `kMaxDelayMinutes` 180, `kGiveUpAfter` 1 day, `kKeepSentFor` 30 days, `kCleanEvery` 1 minute. While mails wait the senders don't pause, so the throughput is 4 mails side by side at the speed of the mail server; one connection per mail (a new curl handle each time).

## 8. How it is tested

There is no C++ unit test file for this module. (unclear: nothing in `backend/tests` tests `mail.cpp` directly; `backend/tests/auth_test.cpp` only tests `normalize_email`.) The end-to-end tests use a fake SMTP server in `backend/tests/e2e/harness.py` (`FakeSmtp`, `mails`, `mail_to`, `mail_text`; port `SMTP_PORT`). `mail_to` is used in `accounts.py`, `website.py`, `alerts.py`, `billing.py`, `security.py`, `server_code.py`. `billing.py` also counts `mail_outbox` rows with `notice`. `test_every_mail` in `admin_gate.py` puts every kind of `templates` in the queue in both languages and reads what arrives, a kind without its branch in `content_of` fails there. `test_codes` in `accounts.py` checks that a code passes 300 waiting mails and that one that ran out isn't sent. See `backend/tests/ARCHITECTURE.md`.

## 9. How to add or change

1. New mail kind: add `kMyThing = "my_thing"` in `templates` (`mail.hpp`); add an `else if` branch in `content_of` before the final `else` with subject, title, lines (first is the greeting), facts, button/link, note, English and Turkish; a mail that a person waits for also goes into `priority_of`; call `mail::send` or `send_to_user` where the event happens. Add an e2e check with `mail_to(address, "my_thing")`.
2. Look: change `html_of` / `plain_of`; keep `escape` on dynamic parts.
3. Retry: change constants at the top of `mail.cpp` or the `minutes` formula in `send_waiting`.
4. New language: `content_of` uses `tr = language == "tr"` ternaries; turn them into a lookup, and update `html_of` footer and `send`.
5. SMTP mode: edit `deliver` and the config fields in `core/config.hpp`.
6. Table change: add a new migration; never edit `047_mail_outbox.sql`.
