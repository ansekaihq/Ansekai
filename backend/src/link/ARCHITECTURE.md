# ARCHITECTURE: link (the Self protocol over TCP and UDP)

Words first. **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine it is built on; it moves bytes. A **session** is one logged-in client. A **game** is one customer game; sessions belong to a game. A **room** is a match-like group of players; its sessions have a game id that starts with `rooms::kSocketPrefix` ("room:"). A **push** is a message the server starts. Detailed per-function notes: [guide/en/backend-link/part-1.md](../../../guide/en/backend-link/part-1.md). Index: [guide/en/backend-link/README.md](../../../guide/en/backend-link/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## 1. The parts and how they talk

```
             +-----------------------------------------------+
HTTPS ------>| players/routes.cpp  link_session              |
(TLS)        |   cipher_from -> SessionTable::create         |
             |   encapsulate -> derive_key (kem.cpp)         |
             +----------------------+------------------------+
                                    | shared_ptr<Session>
                                    v
                         +---------------------+        remove_game()  <- players/stopped.cpp
                         |    SessionTable     |<----------------------- rooms/rooms.cpp
                         |  (mutex, 200000)    |        expire()       <- 10 s timer in Server::run
                         +----------+----------+
                                    | find(id)  (per packet)
 TCP/UDP packets                    v
 ----------------> +------------------------------------------+
                   | Server::run  (one tsunagi::Loop thread)  |
                   | take_packet -> take_route -> take_message|
                   | send_message -> seal -> send_bytes       |
                   +----+------------------------------+------+
                        | submit({game|address, game}) ^ loop.post(answer)
                        v                              |
                   core::ThreadPool (8 threads) --> Handler (main.cpp lambda)
                                                     |- rooms::link_message
                                                     '- players::link_call
```

- `cipher.cpp` is a pure function pair (`seal`, `open`). No state except a static cipher cache.
- `kem.cpp` is two pure functions (`encapsulate`, `derive_key`).
- `sessions.cpp` holds the table and the replay window.
- `server.cpp` holds all network logic. Everything in its anonymous namespace works on `State` and runs on the loop thread.

## 2. Main data flows

### 2.1 Opening a session (over TLS, not in this module's network code)

```
client --POST (publicKey optional)--> link_session
   encapsulate(alg, publicKey) -> {ciphertext, secret}
   SessionTable::create(game, cipher, ordered, ip, counts_for) -> Session{id 16 random, key 32 random}, or none: table, game or address full
   key = derive_key(secret, key)         (HKDF-SHA256, salt = TLS key, info "ansekai link key")
   route marks the TLS source address as proven
client <-- sessionId, key, ciphertext, ports
```
The id must not leave before the key is final and the proof fields are set.

### 2.2 One request

```
packet = [ver 1][session id 16][counter 8][ seal( kind 1 | msg id 4 | JSON ) + tag 16 ]
TCP: [size 4] in front of the packet.

take_packet: size ok? version 1? find(id)? open() with nonce(dir 0, counter)? accept_counter()?
             -- any failure: drop silently, no answer --
take_route:  remember via/connection/peer/ip; prove address (TCP at once; UDP by probe)
take_message:
   answer stored for id?  -> send it again
   running?               -> ignore
   unordered              -> run
   ordered: came before   -> ignore; a move or an input gets its empty answer again
            Passes  (move, ack, pong of a room) -> quick at once, also while a call runs
            Follows (input of a room)           -> behind the calls before it that are here
            Ordered (everything else)           -> behind every message before it
run_waiting: while nothing runs, the lowest that waits (256, 64 KB; the next 32 in a module over UDP) has its turn: run_message
   an input older than the newest one that ran -> empty answer, it doesn't run
   a missing message: module over UDP -> waited for, it is sent until its answer comes
                      room over UDP   -> 350 ms, then skipped; it still runs once if it comes
                      TCP             -> skipped at once, nothing comes out of order there
run_message: running.insert(id); ThreadPool.submit(lane = counts_for|address, group = counts_for, Handler)
   (refused: it keeps its place, the next packet of the client tries again)
loop.post -> finish_message: running.erase;
             send_message(kResponse); keep_answer (64, or 320 of the last 12 s, 128 KB; not of an input); run_waiting
```

### 2.3 Push

```
realtime hub channel(game_id, callback)   (any thread)
   callback -> loop.post -> weak_ptr<Session>.lock -> send_message(kPush, id 0, text)
```
The channel is created on the first request of the session (`open_channel`).

### 2.4 Address proof (UDP)

```
new address -> unproven_in += size
send to it only while unproven_out + size <= 3 * unproven_in
no probe or 250 ms passed -> send kProbe(8 random bytes)
client sends kProbeBack with the same 8 bytes -> address goes to proven_ips (max 4)
TCP packet -> proven at once
```

## 3. State and where it lives

| State | Where | Lives until |
|---|---|---|
| `SessionTable::sessions_`, `of_game_`, `of_address_` | memory, behind `mutex_` | removal, `expire` (5 min quiet, or 30 s without a first packet), `remove_game`, process end |
| `held_`, the bytes that wait or are kept for all sessions | one shared atomic | a session gives its part back when it goes |
| `core::Places` of the TCP connections | memory of `Server::run` | a place as long as its connection |
| `Session` fields (counters, `waiting`, `responses`, `running`, route, proof, `channel`) | memory, loop thread only | the session |
| `State::connections` (TCP) | memory, loop thread only | close, sweep, process end |
| cipher cache (`native` static array) | memory, static | process end |

No database, no files. All session state is lost on restart; clients open a new session. (unclear: how clients notice and reopen; that is in the SDKs.)

## 4. Threads and locks

- One loop thread runs `Server::run` (in a `std::jthread` from `main.cpp`). It owns `State` and every `Session` field except via the table.
- `SessionTable` has one `std::mutex`. `create`, `find`, `remove_game`, `expire` take it. `forget` expects it held. `find` returns a `shared_ptr` so a session stays alive after the lock is dropped.
- 8 pool threads run `Handler`. They must not touch `Session` or `connections`; they return the answer with `loop.post`.
- The hub push callback may run on any thread. It only posts.
- `remove_game` and `expire` run from other threads (HTTP side, timer) and only erase table entries. A session being used by the loop stays valid through its `shared_ptr`.
- Pool limits: 8 threads, queue 1024, 64 queued jobs per lane (one address of a game), 256 queued jobs and 4 threads per group (game; a session of a room counts for the game of the room, `Session::counts_for`).

## 5. Failure and recovery

| What goes wrong | What happens |
|---|---|
| bad tag, old counter, unknown session, bad version, short packet | dropped, no reply |
| pool queue, lane or group full | the message keeps its place and the next packet of its client tries again |
| more than 256 messages or 64 KB wait | UDP: dropped, a client resends a call; TCP: answered with `busy` |
| a move or an input of a room gets lost | nothing waits for it, a call behind it goes on after 350 ms |
| a client says nothing for 10 s | what waits is dropped, it runs when it comes again |
| an address has all of its TCP places | the new connection closes at once |
| TCP peer does not read (`writable()` false) or buffer alloc fails | connection closed |
| TCP frame over 16 KiB, or `pending` over 4 + 2*16 KiB | connection closed |
| TCP connection silent: 30 s without a first valid packet, 30 s after its session left it, or 5 min quiet | closed by the 10 s sweep |
| `listen` or `bind` fails | `run` throws; `main.cpp` prints "link server failed"; the rest of the backend keeps running |
| a cipher missing in OpenSSL | `native` throws for every cipher |
| `Handler` throws | logged, the message gets an empty answer and the session goes on with the next one |
| session table, or the share of the game or the address full | `create` returns null; the HTTPS route answers busy |
| restart | all sessions gone |

## 6. Security boundaries

Trusts: the HTTPS route (it creates sessions and sets the first proven address); OpenSSL.

Checks on every packet: size, version, session id, AEAD tag over header and message, then the replay window (after the tag, so forged packets cannot burn counters). The nonce has a direction byte, so the two directions never share a nonce. No reply on failure, so scanners learn nothing. UDP amplification is bounded by the 3x rule and probes. Shares of the table: 20000 of 200000 sessions for one game, 512 for one address (an IPv6 /64 is one). A session without a packet goes after 30 s. What sessions keep for later (messages before their turn, answers) is limited per session and to 256 MB for all. TCP connections: 256 per address. Key = HKDF(KEM secret, salt TLS key), so one broken part is not enough.

The JSON content is checked by the `Handler`; callers pass a 32 byte key to `key_for`.

## 7. Performance limits

- Sessions: 200000 total, 20000 per game, 512 per address.
- Loop: 1024 entries, 1024 receive buffers of 2048 bytes (a practical UDP packet limit). TCP packet max 16384.
- Pool: 8 threads, queue 1024, lane 64, group 256 and 4 threads.
- Per session: 256 waiting (64 KB), 64 gaps, 256 ranges of skipped ids, 64 stored answers, or 320 of the last 12 s (128 KB), 4 proven addresses, replay window 64.
- Everything but handlers is on one thread, so it must stay fast. Cipher fetch is done once.

## 8. How it is tested

- `backend/tests/e2e/connections.py`: `test_links` (sealed TCP and UDP links, KEM link), `test_link_new_address` (address change and proof), `test_limits`, `test_exclusive_connections`.
- `backend/tests/e2e/rooms.py`: `test_lost_messages` (moves, inputs and calls that get lost over UDP and TCP, and more calls than the threads have room for).
- `backend/tests/e2e/clients.py`: Python clients (`UdpLink`, `open_link`, `kem_link`, `udp_from`) that speak the protocol.
- `backend/tests/e2e/security.py`: a link connection that sends nothing is closed.
- `backend/tests/e2e/fuzz.py`: noise to the TCP and UDP link ports.
- `backend/tests/link_test.cpp`: `messages_wait_for_their_turn`, `a_lost_move_holds_up_nothing`, `gaps_stay_small`, `a_bad_network`, `answers_are_kept`, `the_table_is_shared` (the limits of `Session` and `SessionTable`, without a network). (unclear: whether the SDK repos have their own tests.)

## 9. How to add or change

1. **New cipher**: add the enum value at the end of `Cipher` (the value is an array index in `native`), extend `name_of`, the array size in `native`, and `cipher_from`; allow the setting value in the players module; update the SDKs.
2. **New message kind**: add a `constexpr` in `server.cpp`, handle it in `take_message` or `take_route`, update the comment in `server.hpp` and the protocol doc in `SDKs/native`.
3. **Change a limit**: edit the constants at the top of `sessions.cpp` or `server.cpp`. The window cannot exceed 64 (a `uint64_t` bitmap).
4. **New key exchange algorithm**: `encapsulate` takes the name from the caller; change `algorithm_of` and the validation in `src/players/routes.cpp`, and the SDKs.
5. **Change handler routing**: edit the lambda in `src/main.cpp`.
6. **Send something new from the server**: use `send_message` and `send_bytes` on the loop thread only, so the amplification limit and the counter stay correct.
