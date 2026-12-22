# Architecture of the mail module

Files: `backend/include/ansekai/mail/mail.hpp`, `backend/src/mail/mail.cpp`, table `mail_outbox` (`backend/migrations/047_mail_outbox.sql`). Per-function detail: [guide part-1](../../../guide/en/backend-mail/part-1.md). Index: [README](../../../guide/en/backend-mail/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Terms: Ansekai is the game backend platform; "main" is its central server (main database and panel); a "template" is a kind of mail.

## 1. The parts and how they talk

```
 request threads                         mail thread (jthread in main.cpp)
 ---------------                         --------------------------------
 mail::send / send_to_user               mail::run  (every 3 s)
     |  INSERT                               |  current() config copy
     v                                       v
 [ mail_outbox ] <------- SELECT/UPDATE -- send_waiting
                                             |- content_of  (text per template, en/tr)
                                             |- message_of  (headers + MIME)
                                             |    |- html_of, plain_of, attachment/picture
                                             '- deliver     (libcurl SMTP)
```

Layers inside `mail.cpp`: (1) content (`content_of`), (2) rendering (`html_of`, `plain_of`), (3) MIME (`message_of`, `attachment`, `picture`, `base64`, `wrapped`, `header_text`, `mailbox_header`, `address_of`), (4) delivery and queue (`deliver`, `read_upload`, `send_waiting`, `run`). Public API is the header only; everything else is in an anonymous namespace.

## 2. Main data flows

Sending (request side):
```
caller -> send(db, to, template, values)
            |- no '@' in to          -> return, nothing
            |- enabled() is false    -> log "mail off ...", mail dropped
            '- INSERT mail_outbox (to_address, template, language = site::settings()->language, values)
               DB error -> logged only ("couldn't wait"), never thrown
send_to_user: SELECT email, display_name by id -> no email: return -> add "name" -> send
```

Queue round (thread side):
```
send_waiting:
  SELECT id,to,template,language,values,attempts
    WHERE sent_at IS NULL AND next_at <= now() ORDER BY id LIMIT 20 (kBatch)
  per row: parse values (bad JSON -> {}) -> content_of -> message_of -> deliver
     ok     -> sent_at=now(), attempts+1, last_error=NULL
     fail   -> attempts+1, last_error=curl text, next_at=now()+min(2^min(attempts,8),180) min
  DELETE sent > 30 days ago, or unsent > 1 day old
```

## 3. State and where it lives

| State | Where | Life |
|---|---|---|
| The queue and its history | table `mail_outbox` (columns id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at; partial index `mail_outbox_waiting` on `next_at` where unsent) | database, survives restarts |
| SMTP settings | global `server` (`std::optional<core::Config>`) | memory, set by `configure` |
| Logo bytes | static map in `picture`, read once from `ANSEKAI_SOURCE_DIR "/mail/logo.png"` | memory until exit; edit needs restart |
| Mail text | built on the fly | never stored (only template, language, values are) |

## 4. Threads and locks

- One sender thread (`std::jthread` in `src/main.cpp`) runs `run`. It uses its own connection `db::thread_connection()`.
- Request threads call `send` with their own database object. They never block on SMTP.
- `mutex` guards `server` (`configure` writes, `current` reads a copy). `picture` has its own mutex for its map. `run` also holds a local mutex only for `condition_variable_any::wait_for`.
- Mails go out one by one in a round; a slow server delays the batch (timeout `kTimeoutSeconds` = 20 s per mail).
- No row lock (`FOR UPDATE SKIP LOCKED`) is used. (unclear: with two main servers on one database, the same mail could be sent twice.)

## 5. How it fails and recovers

- SMTP down or refusing: row stays, `last_error` set, retry with growing delay (2, 4, 8 ... capped at 180 minutes), dropped after 1 day.
- Process restart: nothing lost, rows are in the database.
- Mail off (`smtp_host` empty): `send` drops the mail and only logs; old rows wait but `run` skips rounds. Mails dropped while off are not queued for later.
- DB error in `send`: logged, swallowed (a mail must not break the action it reports). In `send_to_user` the user lookup is outside the try, so its error reaches the caller.
- Error thrown inside `send_waiting` (for example wrong JSON type in `values` read by `value("minutes", 10)`): caught in `run` and printed as `mail failed: ...`; the same row is picked again next round because there is no per-row catch. (unclear: whether any caller can produce such values)
- Shutdown: `run` loops on `while (!wake.wait_for(lock, stop, kRound, [] { return false; }))`. (unclear: this overload returns the predicate value, which is always false, so a stop may not end the loop by itself; verify shutdown before relying on it.)

## 6. Security boundaries

- Trusts: the caller for the `to` address (only checks it has `@`; (unclear: no line-break strip in `send`)), the caller for `notice` and `alert` texts (not translated), `request.peer` for `client_address` (the server sets it; forwarding headers are not read here).
- Checks: `header_text` replaces `\r` and `\n` so a subject cannot add headers; `escape` HTML-escapes all dynamic text; `greeting_name` keeps names to 32 bytes of letters, digits, space, `-`, `'`, `_` and non-ASCII; STARTTLS mode requires TLS (`CURLUSESSL_ALL`, no silent fallback); `values` is parsed without exceptions.
- SMTP password lives in `core::Config`, only used when `smtp_username` is not empty.

## 7. Performance limits

`kRound` 3 s, `kBatch` 20 per round, `kTimeoutSeconds` 20, `kMaxDelayMinutes` 180, `kGiveUpAfter` 1 day, `kKeepSentFor` 30 days. Throughput is therefore about 20 mails per 3 seconds at best; one connection per mail (a new curl handle each time).

## 8. How it is tested

There is no C++ unit test file for this module. (unclear: nothing in `backend/tests` tests `mail.cpp` directly; `backend/tests/auth_test.cpp` only tests `normalize_email`.) The end-to-end tests use a fake SMTP server in `backend/tests/e2e/harness.py` (`FakeSmtp`, `mails`, `mail_to`, `mail_text`; port `SMTP_PORT`). `mail_to` is used in `accounts.py`, `website.py`, `alerts.py`, `billing.py`, `security.py`, `server_code.py`. `billing.py` also counts `mail_outbox` rows with `notice`. See `backend/tests/ARCHITECTURE.md`.

## 9. How to add or change

1. New mail kind: add `kMyThing = "my_thing"` in `templates` (`mail.hpp`); add an `else if` branch in `content_of` before the final `else` with subject, title, lines (first is the greeting), facts, button/link, note, English and Turkish; call `mail::send` or `send_to_user` where the event happens. Add an e2e check with `mail_to(address, "my_thing")`.
2. Look: change `html_of` / `plain_of`; keep `escape` on dynamic parts.
3. Retry: change constants at the top of `mail.cpp` or the `minutes` formula in `send_waiting`.
4. New language: `content_of` uses `tr = language == "tr"` ternaries; turn them into a lookup, and update `html_of` footer and `send`.
5. SMTP mode: edit `deliver` and the config fields in `core/config.hpp`.
6. Table change: add a new migration; never edit `047_mail_outbox.sql`.
