# backend-mail — part 1: the mail outbox and sender (mail.hpp, mail.cpp)

## What this part is

Ansekai (the game backend platform; its panel is the website where developers manage games) sends emails to people. It sends sign-in codes, welcome mails, alerts for admins, plan changes and so on. This module is the whole mail system. It is two files: the public header `backend/include/ansekai/mail/mail.hpp` and the code `backend/src/mail/mail.cpp`.

The key idea: a request never talks to the mail server. When some code wants a mail sent, it calls `mail::send`. That only writes one row into the database table `mail_outbox` and returns. A separate background thread (`mail::run`) wakes every 3 seconds, reads waiting rows, builds the email text, and delivers it over SMTP (the standard mail protocol) using libcurl. If the mail server is down, the row stays and is retried later with longer and longer waits. After one day the row is given up. Because the queue lives in the database, a restart of the server loses nothing.

Words used here: "main" is the central Ansekai server that owns the main database and the panel. "Template" is the name of a kind of mail (for example `welcome`); the code for each kind, in English and Turkish, is inside `content_of`. "Values" is a small JSON object that fills a template (for example the code, the time, the game name). "Config" is `core::Config`, the settings loaded at start.

## How it works from start to finish

```
caller (auth, billing, games, site, usage ...)
   |  mail::send(db, "a@b.com", templates::kSignInCode, {code, minutes})
   v
INSERT INTO mail_outbox (to_address, template, language, values)
   .
   .   (every 3 seconds, on the thread started in main.cpp)
   v
mail::run  -> send_waiting(db, config)
   |  SELECT up to 20 rows: sent_at IS NULL AND next_at <= now()
   |  for each row:
   |     content_of(template, language, values, public_url)   -> Content
   |     message_of(config, to, template, content, tr)        -> full MIME text
   |           html_of(...)  plain_of(...)  attachment(logo)
   |     deliver(config, to, message)                         -> curl SMTP
   |  ok     -> UPDATE sent_at = now()
   |  failed -> attempts+1, next_at = now() + delay, last_error = curl text
   v
DELETE old rows (sent over 30 days ago, or unsent over 1 day old)
```

Start-up (in `src/main.cpp`): `mail::configure(config)` stores the config, then a `std::jthread` runs `mail::run(stop)`. The jthread's stop token ends the loop at shutdown.

Who calls the public functions (checked with grep):
- `mail::configure`, `mail::run`: only `src/main.cpp`.
- `mail::enabled`: `src/auth/codes.cpp` (it checks before it issues an email code).
- `mail::client_address`: `src/auth/routes.cpp` (puts the visitor address into the "signed in" mail).
- `mail::send` / `mail::send_to_user`: `src/auth/routes.cpp`, `src/auth/codes.cpp`, `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/site/pre_registrations.cpp`, `src/site/alerts.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp`, `src/site/notify.cpp`, `src/billing/billing.cpp`.

## Files

### `backend/include/ansekai/mail/mail.hpp` — the public face of the mail module

The header lists which mails exist (template names) and four functions plus `run`. It includes `core/config.hpp`, `db/database.hpp`, `http/request.hpp`, nlohmann json, `<stop_token>` and `<string>`. Everything is in namespace `ansekai::mail`.

#### `namespace templates` (constants)
A list of `inline constexpr const char *` names. The string is stored in the `template` column and compared in `content_of`. Each has a subject and a text in both languages (English `en`, Turkish `tr`).

| Constant | Value | When it is used |
|---|---|---|
| `kWelcome` | `welcome` | An account was made. |
| `kSignedIn` | `signed_in` | Someone signed in to the account. |
| `kSignInCode` | `sign_in_code` | Code that finishes a sign in. |
| `kSignUpCode` | `sign_up_code` | Code proving the sign-up email is real. |
| `kResetCode` | `reset_code` | Code for a new password. |
| `kEmailCode` | `email_code` | Code proving a new email of an account is real. |
| `kPasswordChanged` | `password_changed` | A new password was set with a code. |
| `kEmailChanged` | `email_changed` | Account moved to another email; sent to the old address. |
| `kAccountExists` | `account_exists` | Sign up or email move toward an address that already has an account, sent instead of a code. |
| `kPreRegistered` | `pre_registered` | A pre-registration came in. |
| `kPreApproved` | `pre_approved` | Admin accepted it. |
| `kPreRejected` | `pre_rejected` | Admin turned it away. |
| `kGameCreated` | `game_created` | A game was created. |
| `kGameDeleted` | `game_deleted` | A game was deleted. |
| `kSecurityChanged` | `security_changed` | How players of a game sign in or keep tokens changed (also deploy keys). |
| `kPlanChanged` | `plan_changed` | Plan of an account changed. |
| `kPlanRequested` | `plan_requested` | An account asked for a plan; sent to admins. |
| `kPlanRequestRejected` | `plan_request_rejected` | Admin rejected the request. |
| `kPaymentsChanged` | `payments_changed` | Payments or prices changed (three forms, see `content_of`). |
| `kOverageLimit` | `overage_limit` | A game or account hit its overage limit. |
| `kAlert` | `alert` | A server problem, sent to admins. |
| `kAccountHeld` | `account_held` | Account suspended or banned. |
| `kAccountReleased` | `account_released` | Account opened again. |
| `kNotice` | `notice` | An event the developer asked to hear of, like a low balance. |

Note: the comment on `kAlert` in the header has three comments glued on one line (the alert, overage and payments comments got merged); only the first applies to `kAlert`.

#### `void configure(const core::Config &config)`
Stores a copy of the whole config in a mutex-guarded global. Only the mail fields matter. Called once at start. No mail goes out while `smtp_host` is empty.

#### `bool enabled()`
True when a config was stored and its `smtp_host` is not empty. Used by `send` and by the code-issuing code in auth.

#### `void send(db::Database &database, const std::string &to, const char *template_name, const nlohmann::json &values = object())`
Puts a mail in line. Parameters: the database, the destination address, a template name (use the `templates::` constants), and the values JSON. Returns nothing. Side effect: one INSERT into `mail_outbox`.

#### `void send_to_user(db::Database &database, const std::string &user_id, const char *template_name, const nlohmann::json &values = object())`
Same, but by account id. An account with no email gets nothing.

#### `std::string client_address(const http::Request &request)`
The address of the visitor. Returns `request.peer`.

#### `void run(std::stop_token stop)`
The sender loop. Blocks the current thread; meant to end when the stop is requested (see the `run` entry below for a doubt about that).

### `backend/src/mail/mail.cpp` — queue writer, mail text builder, SMTP sender

The file is built in four layers: (1) text content per template (`content_of`), (2) rendering to HTML and plain text (`html_of`, `plain_of`), (3) MIME packaging (`message_of`, `attachment`, `picture`, base64 helpers), (4) delivery and the queue loop (`deliver`, `send_waiting`, `run`). Everything private sits in an anonymous namespace.

#### File-level constants
Defined above the anonymous namespace (see the table at the end): `kRound`, `kBatch`, `kTimeoutSeconds`, `kMaxDelayMinutes`, `kGiveUpAfter`, `kKeepSentFor`.

#### Globals `mutex`, `server`
`mutex` guards `server`, an `std::optional<core::Config>`. Written by `configure`, read by `current`.

#### `struct Content`
What a mail says, before it becomes HTML or text. Fields: `subject`, `title` (first line of the text part), `lines` (paragraphs; the first is always the greeting), `facts` (label/value pairs shown in a box, like time and address), `button` (button label), `link` (button target), `note` (small text under the button).

#### `std::string escape(const std::string &text)`
HTML-escapes `& < > "`. Every dynamic text in the HTML goes through it so a name or title cannot inject HTML. Used by `html_of`.

#### `std::string base64(std::string_view data)`
Plain base64 encoder (standard alphabet, `=` padding). Used for the text body, HTML body, picture bytes and for non-ASCII header words.

#### `std::string wrapped(const std::string &encoded)`
Cuts a base64 string into lines of 76 chars, each ended with `\r\n` (mail lines must stay short).

#### `std::string greeting_name(const std::string &name)`
Safety filter for the display name that a user typed at sign up. The name goes into a mail signed by the site, so a sentence or link there would look like it came from Ansekai. The name is used only if it is at most 32 bytes and every byte is a letter, digit, space, `-`, `'`, `_` or a byte >= 128 (non-ASCII letters, so Turkish names work). Otherwise returns an empty string and the hello has no name.

#### `std::string header_text(std::string text)`
Prepares a header value (the subject). First replaces `\r` and `\n` with spaces: without this, an alert title sent by a member could end the header and add new headers to an admin mail (header injection). If the text has any non-ASCII byte it is encoded as `=?UTF-8?B?...?=` (RFC 2047 style), else returned as is. Caution: the whole text is one encoded word with no splitting, so a very long non-ASCII subject makes a long header line (unclear: whether servers cut it).

#### `std::string address_of(const std::string &mailbox)`
Takes `Name <address>` and returns `address`; if there are no angle brackets returns the whole text. Note: if `>` is not found after `<` it returns the whole text.

#### `std::string mailbox_header(const std::string &mailbox)`
Builds a From/Reply-To header value. No `<` means the text is used as is. Otherwise the name part is trimmed of trailing spaces, encoded with `header_text`, and joined with `<address>`. An empty name returns the original mailbox.

#### `std::string text_of(const json &values, const char *name)`
Reads a string field from the values JSON. Returns empty when missing or not a string. Used everywhere in `content_of`, so a missing value just becomes empty text, never an error.

#### `Content content_of(template_name, language, values, site)`
The heart of the text. Parameters: template name, language (`tr` means Turkish, anything else English), values, and `site` (the public URL, from `config.public_url`). It builds `dashboard = site + "/dashboard"` and `login = site + "/login"`, and the greeting line: `Hello,` / `Merhaba,`, or with a filtered name `Hi NAME,` / `Merhaba NAME,`. The greeting is always `lines[0]`. Then one branch per template (in this order in the code):

- `welcome`: welcome text, button "Open the panel" to dashboard.
- `alert`: subject is `state + ": " + title`; title is `title`; a `detail` line if given; note tells where alert routes are set (Setup page of admin side). Values: `state`, `title`, `detail`.
- `overage_limit`: says paid use stops until month end (plugins, loops, rooms, Realtime Database, cache, file downloads) while sign-in and Player Data go on. Title mentions `game` if given, else "your account". Button to dashboard.
- `payments_changed` has three shapes, picked by which value is present (checked in this order): `prices` non-empty (value `production` = live prices, else sandbox), then `enabled` non-empty (`on` = payments on, else off), then the default shape using `environment` (`production` = live, else sandbox). All three show facts `When` (`time` + " UTC") and `Address`, and a note "if this wasn't you, change the admin password".
- `signed_in`: facts time and address, note to change password.
- `sign_in_code`, `sign_up_code`, `reset_code`, `email_code`: one shared block. `minutes` comes from `values.value("minutes", 10)` (default 10; note this throws if `minutes` exists but is not a number, which the caller would see as a failed `send_waiting` round, see Things that bite). Each has its own subject, title, line and note (the note says the code works N minutes). Fact: `Code` = `code`.
- `password_changed`: says sessions were closed; button to login.
- `email_changed`: names the new email (`email` value); sent to the old address.
- `account_exists`: if `purpose` equals `auth::codes::kSignUp` says someone began a sign up; otherwise says another account asked to move here. Button to login.
- `pre_registered`, `pre_approved` (button to login), `pre_rejected`.
- `game_created`: subject is game name + "is ready"; fact `Game`, and `Region` when `region` is non-empty; button "Open the game".
- `game_deleted`: fact "Gone for good on" = `purge` value; note says data kept until then.
- `security_changed`: reads `change`: `deploy_key` (action `created`, `scopes`, or else deleted; facts Key and Scopes joined by ", "), `auth_method` (`method` is `email_password`, `guest`, `google` or raw; `enabled` bool), `google_clients` (list `clientIds`, "None" when empty), `guest_cleanup` (`days`, 0 = Off), and any other value is treated as token settings (`type`, `days`, 0 = Forever). After the branch it sets subject, title, adds the `Game` fact at the front, adds a note and button to dashboard.
- `plan_changed`: title with `plan`.
- `plan_requested`: to admins; facts From (`name`), Kind (`kind`), Plan.
- `plan_request_rejected`: names the `plan`; button to dashboard.
- `account_held`: `status` equal `banned` gives "banned" else "suspended"; fact Until (`until`, or "For good" if empty), Reason if given.
- `account_released`: welcome back text.
- `notice`: subject and title are `title`; line is `text`; button to `dashboard + "/balance"`. Both are texts the caller already wrote (English only on purpose).
- Anything else: subject and title are the raw template name (a safe fallback so an unknown name still sends something).

Edge cases: `values` must be an object (the caller `send_waiting` swaps in `{}` if parsing failed). Strings are never escaped here; escaping happens in `html_of`.

#### `std::string html_of(content, tr, site, reply_to, logo)`
Builds the HTML mail. Uses tables and inline styles because mail apps ignore most CSS. Fonts are DM Sans (body) and Fredoka (headline), loaded from Google Fonts when the app allows it, with Helvetica/Arial fallbacks. Layout: a header row with the optional logo image (`cid:logo@ansekai`, 28x28) and the word "Ansekai"; a body with paragraphs (first dark, others grey), the facts table, a pill-shaped button with an arrow (`&rarr;`), the note box; a footer with a sentence ("you get this mail because it is about your Ansekai account"), the site host as link, and a "Support" `mailto:` link when `reply_to` is not empty. A hidden preheader div (preview text in inbox lists) holds the second line, or the title if there is only one line. All dynamic text goes through `escape`. The host is the site URL without the `scheme://` part.

#### `std::string plain_of(const Content &content)`
The text-only version: title, blank line, each line, `label: value` rows, `button: link`, note. Not escaped (plain text).

#### `const std::string &picture(const std::string &name)`
Loads `ANSEKAI_SOURCE_DIR "/mail/" + name + ".png"` from disk once and caches it in a static map guarded by its own mutex. `ANSEKAI_SOURCE_DIR` is the `backend` folder set in CMake (the file in the repo is `backend/mail/logo.png`). A missing file caches an empty string (so no logo is attached). Returns a reference into the map; map entries are never erased, so it stays valid.

#### `std::string attachment(boundary, name)`
One MIME part: inline PNG, base64, `Content-ID: <name@ansekai>`. Only used for `logo`.

#### `std::string message_of(config, to, template_name, content, tr)`
Builds the whole email, ready for SMTP. Headers: `Date` (UTC), `From` (via `mailbox_header`), `To`, `Reply-To` (only when configured), `Subject` (via `header_text`), `Message-ID` (random token + `@` + domain of the From address), `X-Ansekai-Mail` (template name), `MIME-Version`, and `Content-Type: multipart/alternative` with a random boundary (`ansekai-` + `auth::random_token(12)`). Body: first a base64 `text/plain` part, then a `multipart/related` part holding the base64 HTML plus (if `logo.png` loaded) the inline logo. A text-only mail app skips the related part. Caveat: `from.substr(from.find('@') + 1)` assumes the From setting has an `@`; if it has none the domain becomes the whole string (find returns npos, +1 wraps to 0). Also `to` goes into the `To:` header as typed; `send` only checks that it has an `@` (unclear: whether callers validate it further, so a `to` containing a line break could be an issue; `send` does not strip it).

#### `struct Upload`
Holds a pointer to the message and an `offset`; the state for the curl read callback.

#### `std::size_t read_upload(char *buffer, size, count, void *pointer)`
libcurl `READFUNCTION` callback. Copies the next chunk of the message into curl's buffer and returns how many bytes it copied; returning 0 ends the upload.

#### `std::optional<std::string> deliver(config, to, message)`
One SMTP delivery with libcurl. Url is `smtps://` when `smtp_security == "tls"`, else `smtp://`, plus host and port. `MAIL_FROM` is the address part of `mail_from`, `MAIL_RCPT` is `to`. Upload mode with `read_upload`, 20 second timeout (`kTimeoutSeconds`), `NOSIGNAL` (needed in threads). When security is `starttls`, `CURLOPT_USE_SSL = CURLUSESSL_ALL` (the upgrade is required; no silent fallback to plain). Username and password are set only if the username is not empty. Returns `nullopt` on success, otherwise the curl error text. For security `none` it is plain `smtp://` without TLS. Handles are freed by `unique_ptr` deleters. Edge: if `curl_easy_init` returns null this code would pass a null handle (unclear: not guarded).

#### `std::optional<core::Config> current()`
Copy of the stored config under the mutex.

#### `void send_waiting(Database &database, const Config &config)`
One round of the queue. Selects at most `kBatch` (20) rows with `sent_at IS NULL AND next_at <= now()`, ordered by id. Columns: id, to_address, template, language, values as text, attempts. For each row: parse the values (`json::parse(..., nullptr, false)` never throws; a bad value becomes `{}`), build content with `config.public_url` as the site, build the message, deliver. On success: `sent_at = now()`, `attempts + 1`, `last_error = NULL`. On failure: print to stderr, `attempts + 1`, store `last_error`, and set `next_at = now() + minutes`, where `minutes = min(2^min(attempts,8), 180)` (so 2, 4, 8, ... up to 180 minutes max; attempts 8 and more would be 256 but is capped by 180). After the loop it deletes rows: sent over 30 days ago, or still unsent and older than 1 day (given up). Note: a local `site` variable (`site::settings()`) is fetched at the top but not used further in the function (unclear: leftover). Mails are sent one by one in the loop, so a slow server delays the whole batch by up to 20 seconds per mail.

#### `ansekai::mail::configure`
Takes the mutex and assigns `server = config`.

#### `ansekai::mail::enabled`
Returns true if `current()` has a non-empty `smtp_host`.

#### `ansekai::mail::send`
Returns silently if `to` has no `@`. If mail is off (`enabled()` false), logs `mail off, TEMPLATE to ADDRESS isn't sent` to stderr and returns (the mail is dropped, not queued). Otherwise, inside try/catch, it inserts into `mail_outbox` the address, template name, language and the values dumped as JSON. The language is `site::settings()->language` (the site-wide language setting, so mails go in the site language, not the user language). A database error is only logged ("couldn't wait"), because a mail must never break the action it tells about. Dereferences `site::settings()` directly (unclear: assumes it never returns null).

#### `ansekai::mail::send_to_user`
Looks up `email` and `display_name` of the user by id. No row or empty email means return. It copies the values and, if no `name` key exists, adds the display name (used for the hello). Then calls `send`. The query is not inside try/catch, so a DB error here throws to the caller.

#### `ansekai::mail::client_address`
Returns `request.peer`. Per the code comment, the server already put the visitor address there, and a header is believed only from the frontend on this machine.

#### `ansekai::mail::run`
The loop. Uses a `condition_variable_any` with the stop token: `wait_for(lock, stop, kRound, []{return false;})` sleeps 3 seconds but wakes at once on stop. The intent is that the `while` ends at shutdown. (unclear: the C++ standard says this `wait_for` overload returns the value of the predicate, and the predicate here always returns false, so the call would return false even after a stop and the `while` would not end by itself. Check how shutdown really behaves before relying on it.) Every round it reads the config; if missing or host empty it just continues. Otherwise it calls `send_waiting(db::thread_connection(), *config)`, a database connection owned by this thread, in try/catch (errors are printed as `mail failed: ...`).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kRound` | 3 seconds | How often the sender wakes up. |
| `kBatch` | 20 | Max rows taken per round. |
| `kTimeoutSeconds` | 20 | curl timeout of one SMTP delivery. |
| `kMaxDelayMinutes` | 180 | Cap of the wait before a retry. |
| `kGiveUpAfter` | `1 day` | An unsent mail older than this is deleted. |
| `kKeepSentFor` | `30 days` | Sent rows are kept this long, then deleted. |
| retry delay | `min(2^min(attempts,8), 180)` min | Grows with each failure. |
| name limit in greeting | 32 bytes | `greeting_name` drops longer names. |
| default code minutes | 10 | When `minutes` is missing in code mails. |
| base64 line length | 76 | `wrapped`. |
| config `smtp_host` | string | Empty = mail off. |
| config `smtp_port`, `smtp_security` | `starttls` / `tls` / `none` | Port and TLS mode. |
| config `smtp_username`, `smtp_password` | string | Login used only when username not empty. |
| config `mail_from` | e.g. `Ansekai <no-reply@ansekai.app>` | Sender. |
| config `mail_reply_to` | string | Reply-To; empty leaves it out. |
| config `public_url` | string | Base of the links in mails. |
| table `mail_outbox` | migration `047_mail_outbox.sql` | Columns id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at; partial index `mail_outbox_waiting` on `next_at` for unsent rows. |
| `logo.png` | `backend/mail/logo.png` | Optional inline logo. |

## Things that bite

- If `smtp_host` is empty, `send` drops the mail (it only logs). Nothing is queued for later. Setting the host later does not send the old ones.
- `send` swallows database errors but `send_to_user` does not (its lookup is outside the try).
- The language of a mail is the site language at the time of `send`, stored in the row. Changing the site language later does not change mails already queued.
- Never put user-typed text into a header without `header_text` (it strips line breaks). Never put it into HTML without `escape`. `greeting_name` exists for the same reason.
- `content_of` uses `values.value("minutes", 10)` and `values.value("days", 0)` etc. If a caller sends the wrong JSON type, nlohmann throws a type error; it would escape `send_waiting` and stop that whole round, and the same bad row would be picked again every 3 seconds because it is never marked (unclear: no per-row catch around `content_of`). Keep the value types right.
- The sender is single-threaded and sends mails one at a time, so a slow SMTP server slows every mail. Rows stay ordered by id, but a failing row only waits by its own `next_at`.
- Several main servers would race on the same table (unclear: there is no row lock like `FOR UPDATE SKIP LOCKED`, so two senders could send the same mail twice).
- Migrations are append-only: do not edit `047_mail_outbox.sql`; add a new migration for new columns.
- Editing `logo.png` needs a restart; the picture is cached for the life of the process.
- `client_address` trusts `request.peer`; do not read forwarding headers yourself.
- `notice` and `alert` texts come from the caller and are not translated.

## How to change it

1. Add a new mail kind: in `mail.hpp` add a `kMyThing = "my_thing"` constant in `templates`. In `mail.cpp` `content_of` add an `else if (template_name == ansekai::mail::templates::kMyThing)` branch before the final `else`, filling `subject`, `title`, `lines`, optional `facts`, `button`/`link`, `note` for both `tr` and English. Then call `ansekai::mail::send(db, address, ansekai::mail::templates::kMyThing, {{"key", "value"}})` where it happens (or `send_to_user`). Put the template branch for `kPaymentsChanged`-like shared names carefully: branches are checked in order.
2. Change the look: edit `html_of` (colors, fonts, layout) and `plain_of` for text. Keep `escape` on every dynamic part.
3. Change retry behavior: edit `kMaxDelayMinutes`, `kGiveUpAfter`, `kKeepSentFor`, `kBatch`, `kRound` at the top of `mail.cpp`, or the `minutes` formula in `send_waiting`.
4. Add a new language: `content_of` uses `bool tr = language == "tr"` with ternaries everywhere, so a third language means turning those into a lookup. Also update `html_of` (footer, support label) and `send` (the language comes from `site::settings()->language`).
5. Change the SMTP mode: edit `deliver` (URL scheme and `CURLOPT_USE_SSL`) and the config fields in `core/config.hpp` plus where config is loaded.
