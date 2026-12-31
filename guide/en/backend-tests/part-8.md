# backend-tests — part 8: http, limits, link, mails, realtime, rooms, shares, thread pool and tokens tests

## What this part is

Ansekai is the game backend (a C++ server that gives games accounts, rooms, plugins, storage and so on). The folder `Ansekai/backend/tests` holds small test programs. This part covers fifteen of them: `cache_test.cpp`, `code_test.cpp`, `crashes_test.cpp`, `docs_search_test.cpp`, `game_mail_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `link_test.cpp`, `mail_pictures_test.cpp`, `members_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `shares_test.cpp`, `thread_pool_test.cpp` and `tokens_test.cpp`.

Every file is its own program with its own `main()`. There is no test framework (no GoogleTest, no Catch). Each file defines the same macro `ANSEKAI_CHECK(condition)`. If the condition is false, it prints `file:line: check failed: <the condition text>` to stderr and calls `std::abort()`. It does not use `assert`, so it also works in release builds (where `assert` is switched off). The test functions sit in an anonymous namespace and `main()` calls them one by one. A non-zero exit (abort) means the test failed.

The files are registered in `Ansekai/backend/tests/CMakeLists.txt` with the helper function `ansekai_add_test(name source)`. It builds an executable linked to `ansekai_core` (the library with the server code), compiles with `-Wall -Wextra`, and registers it with `add_test`, so `ctest` runs it. None of them needs a database or another machine, `members_test` opens sockets on this one. (The `e2e` test in the same CMake file is different: it needs a local PostgreSQL. It is not in this part.)

Words used here. **Tsunagi** is the io_uring network engine under the server. **Room** is a live match where players share state. **Plugin** is a Luau script that runs on the server. **Replica** is the state copy of a room that is sent to players. **Lane** is a named queue inside the thread pool (usually one lane per game or account). **Hub** is the in-memory publish/subscribe switchboard for realtime events. **Token** is a signed string a player shows to prove who they are.

## How it works from start to finish

```
ctest
  |-- cache_test        -> what goes when the cache gets smaller
  |-- code_test         -> code, bodies, steps and values that end in time, a full machine
  |-- crashes_test      -> code the server died with
  |-- docs_search_test  -> sections and anchors of the docs, questions, pieces of text
  |-- game_mail_test    -> addresses, texts, templates and pictures of mails, where a connection may go, names and days of addresses of ours
  |-- http_test         -> HTTP parser, Router, response head, JSON depth
  |-- limits_test       -> rate limiter, IP networks, policy parsing
  |-- link_test         -> messages, answers and shares of the sessions of TCP and UDP
  |-- mail_pictures_test -> QR codes, cut pictures, fonts and pictures from an address
  |-- members_test      -> waits between members that end in time, certificates, headers
  |-- realtime_test     -> path rules, WebSocket frames, Hub
  |-- rooms_test        -> binary wire values, Replica deltas, History (hit checks)
  |-- shares_test       -> time of a game on the threads, the cache of compiled code, ids
  |-- thread_pool_test  -> fair lanes, limits of a lane and of a group
  `-- tokens_test       -> JWT / PASETO issue and check
```

Each program: `main()` runs its test functions in order. The first failed `ANSEKAI_CHECK` aborts the whole program. If all pass, `cache_test` and `http_test` print `ok`, `code_test` prints `code tests passed`, `crashes_test` prints `crashes tests passed`, `docs_search_test` prints `docs search tests passed`, `game_mail_test` prints `game mail tests passed`, `mail_pictures_test` prints `mail pictures tests passed`, `rooms_test` prints `rooms tests passed`, `shares_test` prints `shares tests passed`, `members_test` prints `members tests passed`, `thread_pool_test` prints `thread pool tests passed`, `link_test` prints `link tests passed`. The others print nothing and return 0.

## Files

### `Ansekai/backend/tests/cache_test.cpp` — what goes when the cache gets smaller

Tests `ansekai/cache/cache.hpp` with a real store in a folder of `/tmp` and a memory of 4 MB. A thread runs `cache::run`, it deletes the objects of many keys. No database: `Owner` is filled by hand.

#### `owner(account, memory)`, `put(...)`, `there(...)`
Private helpers: an account with much room on disk and the part of memory its plan would give it, a write of so many bytes, and whether a key is there.

#### `shrinks_one_game()`
Two games of one account with 1200 keys on disk each. `shrink_game` halves the first one: about 600 keys are left, a key that was read just before stays although it was written first, and the other game has all of its keys. Then `make_room` frees what is asked from the oldest keys of the account and hardly more, and says false when there isn't that much.

#### `drops_games_and_players()`
1200 keys of a game, of nobody and of two players, half in memory and half on disk. `drop_player` takes the keys of one player and leaves a key with the same name in another game; a player without keys changes nothing. `drop_game` takes the rest.

#### `keeps_the_part_of_an_account()`
20,000 keys of two accounts without a part go into a memory that holds a fraction of them. The first key of a third account with a part of its own is still there at the end, the two lost their oldest keys and about as many each.

#### `keys_on_disk_take_memory()`
A hundred keys of 5 KB on disk count in memory with everything but their values: at least `kIndexOverhead` each. The numbers of the game and of the server agree, and both are back where they were after `drop_game`.

#### `a_player_has_its_own_limit()`
A player writes five keys more than `kMaxPlayerKeys`: its five oldest are gone, it can still change the others, and the key of another player stays.

#### `shrinks_an_account()`
700 keys on disk, then the account gets a small one: the next write leaves the newest keys and not more than fits. `shrink_account` with 0 takes the rest.

#### `leaves_what_nobody_uses()`
An account with fifty times the memory there is keeps one key. Two others with a third each fill the memory after another: the second takes back what the first borrowed, the part of the first stays whole, and `keeps_promises` still holds.

#### `shares_what_there_is()`
Twenty accounts are promised two times the memory there is and fill it, then one more comes with half of it. Its part is a fifth of all the parts that are used, so it gets about a fifth of what there is, the others keep a part of theirs, and `keeps_promises` says that they use more of their parts than there is.

### `Ansekai/backend/tests/code_test.cpp` — code, bodies and steps that end in time

Tests `ansekai/plugins/vm.hpp` and `ansekai/worlds/room_world.hpp` with real code in a `LoopMachine` that has no game. `kSlowdown` gives a build with a sanitizer ten times as long.

#### `machine_of(source)`, `tick(machine)`, `resident()`, `seconds_since(start)`
Private helpers: a machine with this code loaded, one tick of it with 100 ms, the memory this process holds, and a clock.

#### `the_library_keeps_the_time()`
Six calls of `string.find`, `string.gsub`, `string.match`, `string.split` and `table.sort` that have much more to do than fits into a tick end as `TimedOut` in time.

#### `the_library_finds_the_same()`
The same functions still find, split and sort what they should, also around the places where they look at the clock.

#### `bodies_come_and_go()`
30,000 bodies join and leave worlds of three sizes without a step in between. A world refuses the body after `maxBodies`, and a raycast finds each of 1500 bodies that joined one by one.

#### `trees_stay_shallow()`
Bodies of a world and parts of a level that lie in unusual ways: the trees of Jolt stay inside the arrays it walks them with (`cmake/jolt-trees.cmake`).

#### `fast_bodies_end_in_time_and_hit()`
Thousands of 2D bullets through bodies, and bullets among bullets, end with the time of the code (`cmake/box2d-hits.cmake`). In a world that has no more pairs to give a bullet stops at a wall and stays there, a pile lies on its floor of tiles and its platform, and a crate far away on its own floor.

#### `pairs_fit_into_the_memory()`
Four full 2D worlds whose bodies all lie on walls: after a step the machine holds no more than its limit and a little.

#### `a_step_ends_in_time()`
4096 bodies in one place: the step ends with the time of the tick. The same number of circles in a 2D world: three steps take less than half a second, because a world that has its pairs looks for no more. Then a `RoomWorld` of 12,000 shapes in one place with 256 objects among them: the step ends and `late()` says so. A small level is never late and its object lands where it should.

#### `a_full_machine_goes_too()`
Code fills its memory to the last byte and throws a number: the error is told, and after twenty of these machines the process holds no more memory than before. A long error is cut at 2000 bytes, any other value and an empty text are "the code failed". Bytes that are no text come out as UTF-8, in errors and in log lines, also cut at their size, and a `step` of a machine whose top failed answers with its error.

#### `a_value_keeps_the_time()`
An answer that holds one table 8000 times that was big once: turning it into JSON ends as `TimedOut` in time.

### `Ansekai/backend/tests/crashes_test.cpp` — code the server died with

Tests `ansekai/core/crashes.hpp`. Each "server" is a child process (`fork`) that calls `watch`, runs code and dies by a signal, the test reads what it left behind. Not part of a build with a sanitizer, which keeps the signals for itself.

#### `dies(game, death, build)`, `fresh(build)`, `wrote(deaths, build)`, `too_deep(level)`
Private helpers: a server that dies this way while code of this game runs, it returns the signal; the games of the deaths nobody heard of yet; a record of deaths some seconds ago; and a function that fills the stack.

#### `a_game_it_died_with_twice_rests()`
After one death the code of the game still runs, after two in a day it rests and another game doesn't. The signal of the death stays what it was. `watch` tells a death once, the rest stays, and another build starts over.

#### `a_rest_ends_and_gets_longer()`
Records with times: two deaths far apart cost nothing, two near ones a day, one more two days, then four at most. A clock that was years ahead makes nobody rest for years, and lines of an older format are left out.

#### `an_account_rests_with_all_of_its_games()`
Two deaths of an account cost nothing, the third one lets all of its games rest, also one nobody saw before. Deaths without an account blame the game alone.

#### `an_admin_lifts_a_rest()`
`lift` lets one game or one account run again, now and after the next start, and the others go on resting.

#### `a_signal_from_outside_ends_it_too()`
A signal another process sent ends the server at once and is written for nobody.

#### `a_death_without_code_blames_nobody()`
A server that dies while no code runs leaves nothing to blame.

#### `a_full_stack_is_written_too()`
The code is written down also when there is no stack left.

#### `code_that_rests_says_why()`
A `LoopMachine` and `inspect` refuse the code of a game that rests with a plain text, the same code of another game runs.

### `Ansekai/backend/tests/game_mail_test.cpp`: what may go into a mail and where it may go

Tests the parts of [game_mail](../backend-game-mail/part-1.md) that need no database: `forms.hpp`, `guard.hpp`, `letter.hpp`, `template.hpp` and [`ready.hpp`](../backend-game-mail/part-3.md). Also the signature of [`aws.hpp`](../backend-site/part-2.md#includeansekaisiteawshpp-and-srcsiteawscpp-calls-to-aws-that-are-signed).

#### `addresses_are_strict()`, `hosts_are_names()`
Lists of good and bad addresses and hosts. Bad are a line break, a second address, quotes, signs old mail servers read as another host, numbers like `127.1` and `0x7f.1`, letters outside of ASCII, and names that are too long.

#### `texts_are_clean()`
Line breaks, control characters and hidden letters go out of a line. Emoji of families, Persian joiners and the flag of England stay. The limit counts letters. A sender name with `@` or a bracket, also in its wide form, is refused.

#### `headers_stay_one()`
A text with a line break or with `=?` in it goes into words of base64. Every line but the first starts with a space and none is longer than 76 signs.

#### `only_public_addresses()`
Both ends of the special ranges of IPv4 are refused and their neighbours are not.

#### `the_test_server_is_one_name()`
The setting of the tests leads one name to one address and port of loopback. IPv6 is refused. Twelve wrong settings throw.

#### `gift()`, `news()`, `wrong_with(content)`, `written(values)`
Private helpers: `gift()` is a good template in the form that 1.21.0 saved, `news()` is one with rows and two languages. The others give the word for what is wrong with a template, and the mail of it with these values.

#### `templates_take_only_what_they_know()`
A template that is read and saved reads back the same. Each changed field gives its word, like `invalid_color` for `url(x)`.

#### `nothing_typed_is_html()`
A script tag in every value stays a text, also in the name of the game. A name in braces that is no parameter stays as it is, and a value isn't read for names again. The two choices stand in both versions of the mail.

#### `links_stay_with_the_developer()`
A name like an address or a phone number is nothing to click, also in the finished bytes of the mail. The value of a link is written as `%XX`. A list of addresses a button may not lead to.

#### `mails_have_an_end()`
A template that is too large is refused, one that grows with its values throws `TooLarge`. Many line breaks become one empty line. Missing and too long values give their word, and `..` as the value of a link is refused.

#### `templates_speak_languages()`
One design has its texts in every language. A language is found by its name, and a missing one follows what the template says. The form of 1.21.0 reads as a template with one language.

#### `parts_look_as_they_are_told()`
Colors, sizes, corners, spaces and widths of a part stand in the HTML, and a value outside of its limits gives its word.

#### `codes_keep_their_words()`
The design of a mail with a code changes how it looks and never what it says. A picture in it takes no text, its alt is the name of the game.

#### `pictures_are_only_pictures()`
A PNG of one point: cut at every place or with any byte changed it is none, and nothing behind its end is kept.

#### `only_known_headers_go_out()`
A letter takes `Reply-To`, `List-Unsubscribe` and `List-Unsubscribe-Post` from outside and writes each as one line. Any other name and a value with a line break throw, `Bcc` and the headers of Amazon too.

#### `names_are_nobody_else()`
Twelve names that are fine, also ones with a brand or a role inside of a longer word (`patriot-games`, `badminton`), and twenty that could be somebody else, with a 0 for an o or a 1 for an l, or two roles in one word (`supportteam`). The same for the name of the sender: "Moonfall Support" says whose support it is, "Support" alone doesn't, and letters of another alphabet that look like ours count as ours. Nine forms that are no name.

#### `a_day_has_its_number()`
`mail_day` for each plan, with a number of the admin that is smaller or larger than the one of the plan, after a change to a smaller plan, and after a stop. `texts_a_day` is three quarters of it.

#### `amazon_knows_the_signature()`
Two calls with a time that stands still: the example "post-vanilla" of the test suite of AWS, and a call to the queue whose signature another program made.

### `Ansekai/backend/tests/docs_search_test.cpp`: the search over the docs

Tests [`docs_search.cpp`](../backend-site/part-1.md#srcsitedocs_searchcpp--the-search-over-the-docs) without a database. The real stems of words come from PostgreSQL, here `stems` cuts "ing", "s" and "e" off, which is enough for the five small pages of `kPages`. `test_docs_mcp` asks the real pages.

#### `stems(words)`, `found(index, question)`, `first(index, question, place)`
Private helpers: the stems, the places of the first 8 answers like `rooms#ending`, and whether the best one is this.

#### `pages_in_parts()`
One page with everything that makes a split hard: comments in a code block, a block of `~~~~` with a shorter one in it, a heading with `##` at its end, one that comes twice, one with a link, `##` without a space and one that four spaces make to code. Each part ends where the next one begins. The title of a page takes no anchor, any other first heading does. A code block nobody closes goes on to the end.

#### `one_heading()`
`below` gives a `##` heading with its `###` ones, a `###` heading alone, in any case and by the anchor. Nothing for a heading that isn't there, for an empty one and for the title.

#### `questions()`
One word and many, whole sentences, words that begin like the one asked for, `ansekai.mail.send` whole and in pieces, `AnsekaiClient` in any case. "how do I", "isn't" and marks find nothing, and a word nobody has takes nothing away from the others.

#### `many_parts()`
Five pages with the same six sections: the answer has 8 places and three of a page at most.

#### `pieces()`
A word in the middle of a long text, and one between letters of two and three bytes: the piece has the word, no half letter and at most 600 bytes.

### `Ansekai/backend/tests/mail_pictures_test.cpp`: QR codes and pictures of mails

Tests the pictures of [game_mail](../backend-game-mail/part-1.md#pixelshpp-and-pixelscpp-the-points-of-a-picture): `pixels.hpp`, `qr.hpp`, `drawing.cpp`, and the fonts, QR codes and addresses of pictures in `template.hpp`. No database.

#### `painted(...)`, `with_sum(...)`, `png_with(...)`, `head_of(...)`, `card()`
Private helpers: a picture of two colors or of noise, with clear points or without. A chunk, a file and a head of a PNG written by hand, always with right sums. `card()` is a template with two QR codes, a picture in two shapes and one from a parameter.

#### `pictures_come_back()`
What `write_png` writes reads back the same, for each of the ways it can write, and `clean_png` changes nothing in it.

#### `broken_pictures_are_none()`
Files whose sums are right and whose content isn't: more points than there are bytes, too many bytes, sides of 0 and 1201, sixteen bits, steps, a kind and a filter that don't exist, a color the palette doesn't have, a file that is cut, and one with two heads. `read_png` takes none of them.

#### `pictures_get_a_shape()`
`cut_to` takes the middle, also of a picture that is one point high. `fit_into` keeps the shape of a wide picture and leaves clear points above and below it.

#### `codes_are_right()`
The QR code of `ABCD-1234` square by square, as another library makes it with the same mask. An empty text and one over `kMaxQrText` give nothing. A strong code is never smaller than a weak one, for every length.

#### `codes_can_be_seen()`
Every shape of squares with every shape of corners, with a logo and without. In the middle of each square the picture has to be as dark as the code says. A logo may hide a twentieth of the squares, and a round corner may lose its edges.

#### `mails_carry_them()`
`drawn` gives four pictures for `card()`: two QR codes, the picture whole and the same one cut. The preview gets the cut one whole, and without its logo a QR code still is one. The HTML and the text have what the codes hold. Then a list of values that lead elsewhere, each `bad_param` with the name of its parameter.

#### `only_what_a_camera_can_read()`
Each wrong field of a QR code, a font, a height and an address of a picture with its word. A fourth QR code is `too_many_qrs`. The design of a mail with a code takes a font, but neither a QR code nor a picture from an address. A design that uses no font is saved without that field.

### `Ansekai/backend/tests/http_test.cpp` — HTTP parser, router and response head

Tests `ansekai/http/request.hpp`, `response.hpp` and `router.hpp`. The parser takes raw bytes from a socket and says: done, need more bytes, bad, too big, or unsupported. It is called by the HTTP server code for every incoming connection.

#### Using declarations and `ANSEKAI_CHECK`
Brings `ParseStatus`, `Request`, `Response`, `Router` and `parse_request` into scope. The macro is described above.

#### `status_of(std::string_view data)`
Private helper. Makes a fresh `Request`, runs `parse_request` on the bytes, and returns only the `status`. Used by the tests below for one-line checks.

#### `parses_a_whole_request()`
Proves a complete GET request parses to `ParseStatus::Done` and `consumed` equals the full length. Proves the method, path and query are split (`/api/hello` and `a=1`). Proves header lookup ignores case (`host`, `X-NAME`), strips spaces around a value (`"  value "` becomes `value`), returns an empty string for a missing header, and that HTTP/1.1 means keep-alive by default.

#### `reads_the_body()`
A POST with `Content-Length: 5` followed by `helloGET`. Proves the body is exactly `hello` and `consumed` is the total minus the 3 extra bytes (`GET`). That is how pipelined requests work: the parser only eats its own request and leaves the rest for the next call.

#### `waits_for_more_bytes()`
Proves a cut request line (`GET / HT`) and a body that is shorter than its `Content-Length` give `Incomplete`, not an error. The server then waits for more bytes.

#### `refuses_bad_requests()`
Proves these are `Invalid`: no HTTP version (`NOT HTTP`), a path that does not start with `/`, a header line without a colon, a non-number `Content-Length`. Proves `Transfer-Encoding: chunked` gives `Unsupported` (the server does not read chunked bodies).

#### `refuses_big_requests()`
Proves size limits. Data longer than `ansekai::http::kMaxRequestSize` (16 KiB) with no end of head gives `TooLarge`. A `Content-Length` of 99999999 gives `TooLarge`. A `Content-Length` of 18446744073709551615 (the biggest 64-bit number) also gives `TooLarge`, so it does not overflow. Then the interesting part: the head (request line plus headers) is limited to `kMaxRequestSize` even when the body is allowed to be big. A head of that size, with or without a complete end, is `TooLarge`. And a POST to `/api/game/plugins/save` with a 100000-byte body is `Done`: that route is allowed a big body (the code comment says routes of code take a big body). The reason for the head limit, from the comment: each piece of a slow body would make the server parse the head again, so a big head would cost a lot of CPU. (unclear: where exactly the per-route big-body allowance is implemented; the test only shows the result.)

#### `reads_connection_close()`
Proves `Connection: Close` (capital C, any case) makes `keep_alive()` false.

#### `router_finds_handlers_and_errors()`
Builds a `Router` with `/ok` (returns body `fine`) and `/bad` (throws `std::runtime_error`). Proves: a matching method and path calls the handler; the wrong method on a known path gives 405; an unknown path gives 404; a handler that throws gives 500 (the exception does not escape).

#### `refuses_a_huge_body()`
Proves `parse_head` gives `TooLarge` and a size of 0 for a `Content-Length` above `kMaxBodySize`, up to 2^64 and beyond it, and takes one of exactly 2^48.

#### `reads_json_of_a_depth()`
Proves `core::parse_json` takes 64 lists inside each other and discards 65, also around an object, and 300,000 without a crash. Brackets inside a text don't count, whatever backslashes stand before the quote, and 500 lists beside each other aren't deep. `core::stored_json` gives null for a number no double holds.

#### `answers_a_head_without_a_body()`
Proves the router gives an answer without a body and `Content-Length: 0` for a `HEAD`, on a path that is there (405) and on one that isn't (404).

#### `writes_the_head()`
Proves `response_head(response, true)` for a default response with body `abc` starts with `HTTP/1.1 200 OK`, has `Content-Length: 3`, has `Connection: keep-alive`, and ends with a blank line (`\r\n\r\n`).

#### `main()`
Runs all of the above in order and prints `ok`.

### `Ansekai/backend/tests/limits_test.cpp` — rate limiter and IP rules

Tests `ansekai/limits/limits.hpp`: `Limiter` (counts requests per game and per IP, in time windows), `Guesses` (wrong passwords of accounts), `line_of` (the /48 of an IPv6 address), `Policy` (rules plus allow and block lists), `parse_policy` (reads a policy from JSON), `network_contains` (is an IP inside a CIDR network such as `10.0.0.0/8`). Time is passed in by the caller as a `Clock::time_point`, so the tests can fake time.

#### Using declarations and `ANSEKAI_CHECK`
Brings `Clock`, `Limiter`, `network_contains`, `parse_policy`, `Policy`, `Scope` and `json` into scope.

#### `at(double seconds)`
Private helper. Turns a number of seconds into a `Clock::time_point` so tests can say "at second 100.1". It is the fake clock.

#### `networks_match()`
Proves `network_contains` for IPv4 (`/8`, `/25`, exact address with no prefix, `/0` matches everything), IPv6 (`/32`), IPv4-mapped IPv6 (`::ffff:1.2.3.9` matches an IPv4 network), and negatives: an IPv6 address never matches an IPv4 network, and garbage text (`not an ip`) is false and does not crash.

#### `bad_policies_are_refused()`
Local lambda `rule(scope, window, max, block)` builds a JSON policy with one rule. Proves `parse_policy` returns a value for a good rule (scope `ip`, window 60, max 10, block 0) and returns nothing (`has_value()` false) for: unknown scope `moon`, window 0, max 0, negative block seconds, an invalid allow address (`999.1.1.1`), a prefix above 32 (`/33`), an empty prefix (`10.0.0.0/`), and JSON that is an array instead of an object. A good allow list (`10.0.0.0/8`, `::1`) is accepted.

#### `block_time_is_kept()`
Policy: same-IP scope, window 10 s, max 3, block 60 s. Three requests at second 100 pass (`status == 0`). The fourth at 100.1 gives 429 with `retry_after == 60`. At second 150 the window is long over but the block is not: still blocked, `retry_after == 11`. At 161 it passes again. So a block lasts its full time and counts down.

#### `scopes_count_differently()`
Proves `Scope::SameIp` counts per address (two IPs each get their own count) and `Scope::AnyIp` counts all addresses together (the second IP is refused after the first used the only slot). For IPv6, addresses in the same /64 count as one (`2001:db8:1:2::1` and `2001:db8:1:2:ffff::9`: the second is refused), and another /64 (`2001:db8:1:3::1`) counts apart. An IPv4-in-IPv6 address (`::ffff:1.1.1.1`) passes first, and then plain `1.1.1.1` is refused, so they share one count (the code comment says they "count apart" from the /64 groups; the check results show they are the same IPv4 key).

#### `games_do_not_share_counts()`
The first argument of `check` is a game key. Proves two games with the same IP and same policy have separate counts.

#### `the_window_slides()`
Policy: 10 s window, max 4. Four requests at 109.0 pass. At 110.5, just past the edge of the time bucket, the old requests still count, so it is 429: a burst at the edge cannot double the limit. At 117.0 it passes. This proves a sliding window, not a hard reset.

#### `lists_win_over_rules()`
With an allow list `10.0.0.0/8`, an address inside passes and one outside gets 403 with code `ip_blocked`. With a block list entry `10.0.0.5` inside an allow list, that one address is refused (403) and `10.0.0.6` passes. These calls use the version of `check` without a time (defaults to now).

#### `a_flood_keeps_blocks()`
The big memory-safety test. The limiter keeps tables of IPs; millions of new addresses would fill memory, so it throws old entries away, oldest-unseen first. The test makes one address (`9.9.9.9`) blocked, and another (`8.8.8.8`) with a policy of 352 requests that is used twice. Then it sends 3,500,000 requests from different generated IPv4 addresses, 0.0005 s apart, and every 10000th step the guesser `8.8.8.8` makes a request (these must all pass: the guesser stays busy and under its 352). After that (at second 1900, still inside the 3600 s block and window) both `9.9.9.9` and `8.8.8.8` must be 429. It proves that a flood of fresh addresses cannot push out a block or a count that is still in use. It is slow on purpose (3.5 million calls).

#### `guesses_count_the_wrong_ones()`
`Guesses(900, 10, 50, 3)`. A hundred tries that are given back leave the count at zero. Then ten from one address pass and the eleventh waits 900 seconds, while another address and another account go on. After 39 more from other addresses the account has its fifty: a new address gets three tries and then waits. The owner takes and gives back a try twenty times from an address of its own (`few` is true each time), and the count of the strangers stays full.

#### `lines_are_wide()`
Two addresses of one /48 have the same `line_of`, two of different /48s don't, and an IPv4 address is its own line.

#### `main()`
Runs the ten tests in order.

### `Ansekai/backend/tests/link_test.cpp` — sessions of TCP and UDP and their limits

Tests `ansekai/link/sessions.hpp` without a network: a `SessionTable` makes the sessions, the test calls what the link server would call.

#### `messages_wait_for_their_turn()`
An ordered session of a module gets messages of 16 KB for ids 3, 2, 5 and 4 while 1 is missing: they wait, also an hour later. One more byte than 64 KB is refused, and `waiting_bytes` and the shared `held` say 64 KB. When 1 comes, `turn` gives each one in order and both counts go back to 0. What waits when a client says nothing is there after 5 seconds and gone after 11 (`give_up_waiting` gets the time as an argument). In a module the same messages keep their order when they come again, in a room each runs when it comes.

#### `a_lost_move_holds_up_nothing()`
A session of a room where message 2 is lost: an input behind it runs at once, a call waits 350 ms for it and an input behind that call stays behind it. A pong passes all of them. When 2 comes after all it runs once and nothing else runs again. One that comes in time keeps its place, and over TCP nothing waits. A call from before a gap of 9,000 moves still runs once.

#### `gaps_stay_small()`
100,000 gaps made on purpose, one of four billion and the last number there is: never more than 65 rows and 256 ranges of skipped ids are kept. In a module over UDP the next 32 wait, elsewhere 256 messages, the next one is refused and is new when it comes again. A client that sends backwards stays within the limits, and with the memory of all sessions full only the message the others wait for finds room.

#### `one_lost_input()`
One of a thousand inputs, 144 a second, is lost: the 999 others run. When a player sends nothing after a gap, `goes_on` says when the last one runs.

#### `a_bad_network(seed, once, loss)`
400 messages of every kind over a network that loses up to 30 % of them, brings them late and more than once, 200 times with another seed: each one that came runs exactly once, the ones of a module in their order, and nothing is left behind.

#### `answers_are_kept()`
Of 400 small answers that come at once the last 320 stay, and 64 of them 13 seconds later. An answer of 1 MB leaves only itself, however big it is. In a session without an order the answer to id 1 that comes after those to 2 to 321 stays, the one to 2 goes. When the session goes, `held` is 0 again.

#### `the_table_is_shared()`
One address (a /64 of IPv6 with a new address each time) gets 512 sessions, for another game it gets none either, and another address still gets one. Then many addresses fill one game: it stops at 20000, another game goes on. `remove_game` gives the places back, to the addresses too.

#### `main()`
Runs them and prints `link tests passed`.

### `Ansekai/backend/tests/realtime_test.cpp` — realtime paths, access rules, WebSocket frames, Hub

Tests `ansekai/realtime/realtime.hpp` (`valid_path`, `parse_rules`, `Access`, `Reader`), `ansekai/realtime/hub.hpp` (`Hub`, channels) and `ansekai/http/websocket.hpp` (`read_frame`, `make_frame`, `socket_accept_key`, `Opcode`, `FrameStatus`, `Frame`). Realtime is the live database/event feature: clients subscribe to paths and hear changes.

#### Using declarations and `ANSEKAI_CHECK`
Names the types above. Includes `<thread>` for the thread test.

#### `masked(uint8_t first, const std::string &payload)`
Private helper. Builds a client-to-server WebSocket frame. `first` is the first byte (FIN bit, reserved bits, opcode). The mask is the fixed bytes 01 02 03 04. If the payload is shorter than 126 it uses a one-byte length; otherwise a 126 marker plus a two-byte length (so it only supports up to 65535 bytes). The payload bytes are XORed with the mask. Browsers must mask frames, so this is how a real client frame looks.

#### `test_paths()`
Proves `valid_path`: accepts `config/version` and `a.b:c-d_e/1` (letters, digits, `. : - _ /`). Rejects empty, leading slash, trailing slash, double slash, a space, and non-ASCII (`ü`). A 256-character path is allowed, 257 is not.

#### `test_rules()`
Parses JSON rules with a `defaultAccess` and a `paths` map. Proves `access_of(path)`: unlisted path gets the default (`Players`); a rule applies to its path and everything below it (`a` rules `a/z`, and `a/b` rules `a/b/c`, the longest match wins so `a/b` is `Server` even though `a` is `Public`); a rule does not match a similar name (`ab`, `a-b` stay `Players`); `shared` on `c/d` does not reach the parent `c`; an unknown value like `moon` falls back to `Public`. Text that is not JSON (`nonsense`) or `{}` gives `Public` for everything. (The last two show the safe-default is open, so the caller must set rules.)

#### `test_frames()`
Proves the WebSocket code:
- `socket_accept_key` returns the right answer for the example in RFC 6455 (`dGhlIHNhbXBsZSBub25jZQ==` gives `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=`).
- `read_frame` reads a masked text frame: payload `hello`, opcode `Text`, `last` true, `consumed` 11.
- A 1000-byte payload with FIN off (0x01) reads and `last` is false (a fragment).
- Every cut of a whole frame (all sizes below the full size) returns `Incomplete`, never a wrong frame.
- `Invalid` for: no mask, reserved bit set, unknown opcode, a control frame (ping 0x09) without FIN, a control frame longer than 125 bytes, and a payload over 16 KiB (`kMaxSocketMessage`).
- A 64-bit length of all 0xff bytes is `Invalid`: a huge size cannot overflow past the checks.
- `make_frame` writes server frames without a mask: `hi` becomes `81 02 'h' 'i'`; 300 bytes use the 126 marker (`7e 01 2c`); 70000 bytes make a 70010-byte frame (10 header bytes for the 64-bit length).

#### `test_hub()`
Single-thread Hub test. `hub.channel(game, callback)` returns a channel; the callback gets the text and a bool. Proves:
- `subscribe` to `events`, `events/summer` and `` (empty = everything) all succeed. One publish to `events/summer/bonus` with `Reader::Anyone` calls the callback once, not three times (one event, one delivery).
- After `unsubscribe("")`, publishing to `eventsnew`, `events-old` (not under `events` as path pieces), and to another game `other` is not heard.
- `Reader::Players` events are heard only after `set_player(true)`; `Reader::Nobody` never reaches a channel; after `set_player(false)` players-only events stop.
- `clear()` removes all subscriptions.
- A channel takes at most 32 subscriptions: the 33rd new path (`path/32`) fails, but re-subscribing to an existing one (`path/0`) is fine.
- After the channel pointer is reset (channel destroyed), publishing does not call the old callback (and does not crash).

#### `test_hub_threads()`
Four threads each make 2000 rounds of: create a channel, subscribe to `a`, publish to `a/b`. Proves no crash or race while channels come and go during publishing (the comment says the sanitizers read this one: it is meant to be run with ASan/TSan). Then the count of heard events must be at least 8000 (each thread hears at least its own event each round). It uses `std::jthread`, whose destructor joins; `threads.clear()` joins them all. (Note: `std::atomic` is used but `<atomic>` is not included directly in the file; it comes in through another header.)

#### `main()`
Runs `test_paths`, `test_rules`, `test_frames`, `test_hub`, `test_hub_threads`.

### `Ansekai/backend/tests/rooms_test.cpp` — wire format, room state replica, hit-check history

Tests three things used by rooms and plugins: `ansekai/wire/wire.hpp` (`Writer`, `Reader`, `to_json`, `Tag`: a compact binary format that replaces JSON), `ansekai/plugins/replica.hpp` (`Replica` and `Viewer`: the room state and what each player has seen) and `ansekai/plugins/history.hpp` (`History`, `Shape`, `Kind`: recent positions of bodies, for server-side hit checks and rollback anti-cheat).

#### Using declarations and `ANSEKAI_CHECK`
Names the types. Includes `<cmath>` and `<map>`.

#### `value_of(const json &value)`
Private helper. Writes a JSON value with `Writer::json` and returns the bytes. Used to make the values passed to `Replica::set`.

#### `struct Client`
A tiny fake game client that understands the binary state packet. Fields: `names` (number to key), `state` (key to value), `seq` (last sequence number).
- `apply(packet)`: reads a packet with `Reader`: first byte must be `kState`; then a sequence number (varint), a `full` flag byte, a time (f64). If `full == 1` it forgets everything. Then three lists, each with a varint count: new names (id and text), changed values (id, json; the id must be known), removed ids (the key and name are erased). Finally `reader.done()` must be true (no leftover bytes). Every step is checked with `ANSEKAI_CHECK`, so a bad packet aborts the test. This is the reference of the packet layout: `kState, seq, full, time, [names], [values], [removed]`.

#### `values_round_trip()`
Proves the binary format:
- A JSON object with text (`Ömer`), ints, a float, an array with a negative and a big number, a bool and null round-trips through `Writer` and `to_json` exactly, and the bytes are shorter than `value.dump()`.
- `Writer::vector(x, y, z)` of three floats takes 13 bytes (one tag plus three 4-byte floats) and reads back as `{x, y, z}`.
- Infinity and NaN become `null`: in a vector too (`x` and `y` null, `z` 1.0), and as a single float.
- Text must be valid UTF-8: `é` is fine; a cut sequence, an overlong sequence (`c0 af`), a surrogate (`ed a0 80`), and a bad key in an object all give null.
- Broken bytes give null: a count that asks for more than there is, and a string length longer than the data.
All of this is because bytes come from a client you do not trust.

#### `reliable_players_get_only_changes()`
Room with a reliable viewer (TCP-like). `replica.set(key, bytes)` stages changes; `flush()` commits them; `delta(viewer, time, binary)` makes the packet for that viewer. Proves:
- First delta holds both keys; the client sees 2 keys. A second delta with no change is empty (empty string).
- Setting `hp` to 90 and setting `position` to the same value: only `hp` is sent, the key text is not in the packet (it goes as a number now) and the packet is under 20 bytes. So same-value writes are not re-sent.
- `remove` of a key and a new key: client drops the removed key and gets the new one. `replica.keys(prefix)` lists keys with that prefix.
- A JSON viewer (`delta(..., false)`) gets a JSON text with `event` `room.state`, `full` true, and a `set` map with names.

#### `unreliable_players_resend_until_acked()`
Viewer with `reliable = false` (UDP-like, packets may be lost). The first packet is "lost". After more changes, the next packet still works alone, because it names the keys again (the server does not know the first one arrived). Then `replica.ack(viewer, client.seq)` tells the server the client has seen that sequence: `viewer.base` becomes that seq. After one more change only the changed value is sent and the key name `time` is no longer in the packet. So: resend until acknowledged, then go small.

#### `removals_have_a_size()`
100,000 keys that come and go inside one change leave nothing behind. Over sixty changes with 2000 long keys each `memory()` stays small: the oldest removals are forgotten. A player that keeps up gets what changed, one that missed them gets the whole state.

#### `a_removal_reaches_a_player_before_its_ack()`
A key came in a packet the player didn't ack yet and is removed: the removal is told in both formats, until the player acks a change after it.

#### `sphere(name, x, y, z, radius, part)`
Private helper that returns a `Shape` of `Kind::Sphere` with a center `a`. The name argument is unused.

#### `history_looks_back()`
`History(4)` keeps 4 frames (the argument is the frame count; the test shows the oldest kept is 1.25 after frames 0 to 2.25 at 0.25 s). `part_index("body")` gives a small number for a part name. Proves:
- Moving sphere target, 10 frames, 1 unit per frame in x. `newest()` is 2.25 and `oldest()` is 1.25.
- `raycast(time, origin, direction, max_distance, ignore_ids)` at a time between two frames finds the target in between (interpolated): id `target`, part `body`, distance about 9.5. A time with the target not near misses; ignoring the id misses; a short max distance misses.
- A time older than the oldest uses the oldest frame. `overlap(time, point, radius, ignore)` finds 1 body.
- `begin(time)` starts a new frame and `forget(id)` removes the body from the new frame only: `at(2.5)` is empty, `at(2.25)` still has it.
- Capsule and box: a ray hits a capsule (`pole`) at distance 9.5 with a normal facing back (z about -1), a box (`crate`) at 9.0, and the capsule end cap at a distance over 9.5.
- 2D mode (`flat = true`): `raycast2d` and `overlap2d` work on the plane and ignore z. A flat sphere is hit even if the ray's z is 7; a flat box hits with a huge z size; result point z is 0 and normal z is 0. A non-flat sphere off the plane (`ball`, z 3) still can be hit by `raycast2d`. The same ray in 3D (`raycast`) misses the drifted sphere. `raycast2d` with a ray that has no 2D direction (only z) returns nothing. `overlap2d` finds 1 and `overlap` (3D) finds none for a point far in z. `at(1).front().shapes.front().flat` is true: the flag is kept.

#### `main()`
Runs the six tests and prints `rooms tests passed`.

### `Ansekai/backend/tests/members_test.cpp` — calls between members that end in time

Tests `ansekai/network/sockets.hpp`, `ansekai/http/collect.hpp`, `response_head`, the rest of a member in `ansekai/network/homes.hpp`, and `certify`, `certified` and `open_addresses` of `ansekai/network/network.hpp`. `Pair` is two ends of one connection, `timed` tells how long something took.

#### `writes_end_in_time()`, `slow_readers_end_too()`
16 MB to a side that reads nothing, and to one that takes 4 KB every 20 ms: `write_all` gives up when its time is over.

#### `writes_break_and_arrive()`
A side that leaves in the middle ends the write at once. 8 MB arrive whole when it stays.

#### `reads_end_in_time()`
A byte every 20 ms doesn't make the time longer, silence neither, and a connection that ends early is no whole read.

#### `connects()`
`connect` takes an address and a name, gives -1 at once for a port nobody listens on, and `lookup` keeps to the family it was given.

#### `answers_have_a_limit()`, `headers_stay_one_line()`
`collect` takes ten bytes with a limit of ten and none after them. A line break in the type of a body or in a header becomes spaces.

#### `members_rest()`
The third call in a row without an answer lets a member rest, an answered one starts the count again, and another member isn't touched.

#### `older_builds()`
`protocol::is_older` with versions, with the number of a release behind them, and with texts that are no version.

#### `certificates()`
A number, null, a list or an object in any field of a certificate makes it none, without an exception. `certify` with a certificate of the year 2100 before it gives one that is a second later.

#### `addresses_stay()`
`open_addresses` step by step: no answer of the name server keeps what is known or, with nothing known, the whole list; a new address keeps the old one for ten minutes; a name without an address keeps nothing of others open.

#### `main()`
Runs them and prints `members tests passed`.

### `Ansekai/backend/tests/shares_test.cpp` — what a game takes of the server

Tests `ansekai/core/allowance.hpp`, `ansekai/plugins/code_cache.hpp`, the names a plugin may offer (`ansekai/plugins/vm.hpp`) and `db::id`.

#### Using declarations and `ANSEKAI_CHECK`
Names `Allowance` and `CodeCache`.

#### `a_second_of_threads()`
An `Allowance` of 1000 microseconds a second and two keys. `busy` spends 1500: it has nothing left now and after 400 ms, but does after 600 ms, and `quiet` is not touched by it. A step of `busy` that `waited` still gets a turn at 1500, and none at 2000. A step of a whole second (1,000,000 microseconds) is paid back in three seconds at most, so it still waits after 1.9 more and goes on after 2.1. After three minutes the key is forgotten and starts with nothing taken. The times are passed in, no clock is waited for.

#### `code_by_its_bytes()`
A `CodeCache` of 9000 bytes with entries of 3000. The third one makes the entry go that waited longest (`two`, because `one` was asked for again), and the code a run still holds stays whole. Code bigger than the whole cache isn't kept and pushes nothing out. The same key twice counts once.

#### `compiled_once()`
`plugins::compiled` asks for the source once, then gives the same pointer. No source, or one that doesn't compile, gives `nullptr`.

#### `names_of_a_plugin()`
Compiles code that registers rpcs in a loop and runs its top with `inspect`: 256 are fine, 257 and 60000 end with "at most 256 rpcs". Then `run` calls one of 300 rpcs: a version that was published with more still works.

#### `ids()`
`db::id` gives an id back as it is, and one in capital letters in small ones. Texts that are none (empty, a word, a wrong digit, a wrong dash, one character too many) become the id with only zeros.

#### `main()`
Runs the five and prints `shares tests passed`.

### `Ansekai/backend/tests/thread_pool_test.cpp` — fair thread pool with lanes

Tests `ansekai/core/thread_pool.hpp`. Constructors: `ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0)` and one that takes a `PoolLimits`. `submit(lane, job)` returns bool (false = the queue, the lane or the group is full); `submit(job)` with no lane also exists. A lane is a name (like a game); the pool runs jobs lane by lane in turn so one noisy lane cannot starve the others.

#### Using declarations and `ANSEKAI_CHECK`
Includes `<future>` and `<mutex>` for the gates.

#### `lanes_take_turns()`
Pool with 1 thread and a queue of 16. The only thread is held busy by a first `flood` job that waits on a gate (a `shared_future`), after signalling that it started. While it is held, three more `flood` jobs, one `quiet` and one `other` are queued. Then the gate opens. The order must be `flood 1, quiet, other, flood 2, flood 3`: round robin between lanes, not first come first served. The local lambda `record(name, last)` pushes the name into a mutex-guarded vector and sets `finished` for the last job. The pool is in its own scope so its destructor finishes before the order is compared.

#### `lane_limit()`
Pool `(1, 8, 2)`: 1 thread, queue 8, at most 2 waiting jobs per lane. With the thread held, `flood` can queue 2 jobs and the third `submit` returns false; `quiet` still fits, and jobs without a lane fit until the whole queue is full (five more, the sixth is refused). Proves one lane cannot fill the whole queue. The gate is opened at the end so the pool can shut down.

#### `group_limits()`
A pool of 4 threads with `{.queue = 32, .lane = 4, .group = 8, .running = 2}`. Ten jobs of the group `flood`, each in a lane of its own, wait on a gate: two run and the queue of the group fills, then a new lane of the group is refused too. A job of another group still runs at once on the free threads, and only two of the flood ever ran. When the gate opens, all of them finish: the places of the group come free one after the other.

#### `lane_threads()`
A pool of 4 threads with `lane_running` 2 and no limit for the group. Six jobs of the lane `flood` wait on a gate: two run. A job of the lane `quiet` in the same group still runs at once. When the gate opens, the other four follow.

#### `main()`
Runs the four and prints `thread pool tests passed`.

### `Ansekai/backend/tests/tokens_test.cpp` — player tokens (JWT and PASETO)

Tests `ansekai/players/tokens.hpp`: `make_token_keys()` (new keys), `issue_token(type, keys, claims)`, `check_token(token, keys, game_id, now)` returning `TokenCheck` (`Valid`, `Expired`, `Invalid`), and `TokenClaims`. Token types in the test: `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`.

#### Using declarations and `ANSEKAI_CHECK`
Names the five symbols above.

#### `kClaims`
Constant `TokenClaims{"game", "player", "session", 1000, 2000}`: game id, player id, session id, issued at 1000, expires at 2000 (the field names are not in this file; read from the order. unclear: exact field names).

#### `every_type_expires_on_time()`
For each token type: valid at time 1999, `Expired` at exactly 2000 and at 9999. So expiry time itself is already expired.

#### `zero_never_ends()`
Claims with expiry 0: valid even at time 4,000,000,000 for each type. Checking for a different game id gives `Invalid`. A token with one character changed in the middle gives `Invalid`.

#### `other_games_and_changed_tokens_fail()`
For each type: wrong game id gives `Invalid`; keys from another `make_token_keys()` give `Invalid`; changing any single character at every 7th position never gives `Valid`.

#### `a_forged_old_token_is_invalid()`
A token signed by other keys with time 9999 (past expiry) must be `Invalid`, not `Expired`. The comment: if an edited expired token looked "expired" it would confirm to an attacker that the rest was right. So the signature is checked before the time.

#### `no_algorithm_tricks()`
Takes an EdDSA token and swaps its header for `{"alg":"none","typ":"JWT"}` (base64): `Invalid`. Also `Invalid`: `a.b`, `a.b.c.d`, `v4.public.` (empty body) and `...`. Proves no "alg none" attack and bad shapes do not crash.

#### `main()`
Runs the five tests.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `ANSEKAI_CHECK` | macro, in every test file | abort with file, line and condition text if false; works in release |
| `ansekai::http::kMaxRequestSize` | 16 KiB (16 * 1024) | max size of an HTTP request head; tested in `refuses_big_requests` |
| `ansekai::http::kMaxSocketMessage` | 16 KiB | max WebSocket payload; the test uses 16 KiB + 1 as invalid |
| Hub subscriptions per channel | 32 (from the test) | the 33rd new path fails to subscribe |
| `valid_path` max length | 256 (from the test) | 257 is refused |
| limiter flood size | 3,500,000 requests | size of the flood in `a_flood_keeps_blocks` |
| hub thread test | 4 threads x 2000 rounds | at least 8000 events must be heard |
| `kState` | 0x93 | first byte of a state packet (`replica.hpp`) |
| `History(4)` | 4 frames | frames kept in the hit-check test |
| `Allowance` | 1000 us a second | the time of one key in `a_second_of_threads` |
| `CodeCache(9000)` | 9000 bytes | the cache of `code_by_its_bytes` |
| `ThreadPool(1, 16)`, `ThreadPool(1, 8, 2)` | threads, queue limit, lane limit | pool sizes used in the tests |
| `ThreadPool(4, {32, 4, 8, 2})` | threads, queue, lane, group, running | the pool of `group_limits` |
| `ThreadPool(4, {32, 8, 16, 0, 2})` | the same, then `lane_running` | the pool of `lane_threads` |
| `kClaims` | game, player, session, 1000, 2000 | claims used for token tests |
| `kMaxQrText` | 200 bytes | the longest text of a QR code, `codes_are_right` tries every length |

## Things that bite

- No framework: the first failed `ANSEKAI_CHECK` aborts the whole program, so you do not see later failures. Run the single test program again after each fix.
- `a_flood_keeps_blocks` makes 3.5 million calls; it is slow, especially with sanitizers.
- `test_hub_threads` is meant for ASan/TSan builds; without sanitizers it only proves no crash.
- `thread_pool_test` relies on the gate and `started` promises. If you add a job that never ends before `open.set_value()`, the test hangs. In `lane_limit` the pool is destroyed after the gate opens.
- `realtime_test.cpp` uses `std::atomic` without including `<atomic>` directly. A header change could break it.
- `masked()` only supports payloads up to 65535 bytes (no 64-bit length form).
- The default for rules that fail to parse is open (`Public`): `parse_rules("nonsense")`. The test locks this in. Do not "fix" it without changing the test and the callers.
- Token tests use fixed times (1000, 2000), not the real clock, so they never flake. Keep it that way.
- `limits_test` uses a fake clock through `at()`; the versions of `check` without a time use the real clock (in `lists_win_over_rules`).
- A new test file does nothing until it is added to `tests/CMakeLists.txt`.

## How to change it

1. Add a new test function to an existing file: write `void my_case()` inside the anonymous namespace using `ANSEKAI_CHECK`, then call it from that file's `main()`. If you forget the call in `main()` it never runs.
2. Add a new test program: create `Ansekai/backend/tests/<name>_test.cpp` with its own `ANSEKAI_CHECK` macro copy and a `main()`, then add `ansekai_add_test(<name>_test <name>_test.cpp)` to `Ansekai/backend/tests/CMakeLists.txt`.
3. Add a new token type to `tokens_test.cpp`: add its name to the three `for (const char *type : {...})` lists (`every_type_expires_on_time`, `zero_never_ends`, `other_games_and_changed_tokens_fail`) and keep `no_algorithm_tricks` in mind.
4. Add a new parse failure to the HTTP parser: add a line in `refuses_bad_requests` (or `refuses_big_requests` for sizes) with `status_of("...")` and the expected `ParseStatus`.
5. Add a new rate limit rule type: extend `bad_policies_are_refused` for refusals and add a behavior test next to `scopes_count_differently`, using `at()` for time.
