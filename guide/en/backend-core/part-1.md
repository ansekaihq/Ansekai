# backend-core — part 1: config, disk helper, JSON, ids, thread pool, watchdog

## What this part is

Ansekai is a game backend: a server that game clients (Godot, Unity, web, native) talk to, plus a web panel for the people who make the games. The backend is a C++ program. This module, `backend-core`, is the small base layer that the rest of the backend stands on. It has eight independent pieces:

- **Config**: one struct (`Config`) that holds every setting of the server, and the code that fills it from environment variables (`load_config`) and from a `.env` file (`load_env_file`).
- **Disk helper**: a way for a normal thread to call **Kura** and wait for the answer. Kura is the project's object store (files and blobs on disk). Kura is built on **Tsunagi**, the io_uring network/IO engine, and Tsunagi works with callbacks and a `Loop` (an event loop). A normal thread does not have a loop, so this part gives each thread one and a helper that blocks until the callback fires.
- **ThreadPool**: a pool of worker threads with a bounded queue, "lanes" (for example one lane per address of a game) and "groups" of lanes (for example one per game), so one busy game or address cannot starve the others.
- **Places**: a counter of open connections, by address and in total. A connection takes a `Place` when it opens and gives it back when it goes.
- **Allowance**: the time of shared threads that each key, like a game, may take in a second. Loops and rooms ask it before every step.
- **Watchdog**: a thread that asks the server's own `/api/health` URL and tells systemd "I am alive". If the server hangs, systemd restarts it.
- **JSON**: the reader every JSON text from outside goes through, and the one for values that were saved before.
- **Ids**: the one check of the server for an id.

Some words used here. **main** is the central server of a network of servers; a **node** is another server in the same network. Each server (main or node) runs this same program. A **room** is a live game session on a server. A **plugin** is a Luau script a game developer uploads that the server runs. A **link** is a game client's connection to the server (the `link_*`, `tcp_port`, `udp_port` settings). A **member** is any server in the network. You do not need all of that for this part, but the config comments use these words.

## How it works from start to finish

```
process start (src/main.cpp)
  |
  |-- load_env_file(<source dir>/.env)   put KEY=VALUE lines into the environment
  |        (values already in the real environment win)
  |-- load_config()                      read env -> Config, validate, throw if wrong
  |-- ... configure other modules with Config ...
  |-- std::jthread( watchdog::run(stop, config) )   starts early, so slow migrations count as "starting"
  |-- ... database, HTTP server, link server, loops ...
  |
  |   anywhere in the server:
  |     ThreadPool pool(threads, {.queue, .lane, .group, .running})
  |     pool.submit({"address", "game"}, job)  -> true (queued)  /  false (queue, lane or group full)
  |     worker thread: next lane in turn whose group has a thread left, run one job, lane goes to the back
  |
  |     Places places(of_address, total)
  |     connection.place = places.take(ip)     -> empty: close it   (given back when the connection goes)
  |
  |   storage / cache modules, on a pool or ticker thread:
  |     loop = thread_loop()                       (one Tsunagi Loop per thread)
  |     result = wait_for<T>(loop, [&](callback){ store.some_call(loop, ..., callback); })
  |     -> blocks this thread until Kura answers
  v
SIGTERM/SIGINT -> stop_token fires -> watchdog thread wakes and ends; ThreadPool destructor joins workers
```

Order matters at startup: `load_env_file` must run before `load_config`, because `load_config` only reads the environment. `load_env_file` never overwrites a variable that is already set, so a real environment variable (for example from systemd) beats the `.env` file.

## Files

### `Ansekai/backend/include/ansekai/core/config.hpp` — the Config struct and the two loader declarations

This header defines `ansekai::core::Config`, a plain struct with one field per setting, and declares two functions. Fields marked with a default (`= 30`) have a default in the struct itself. Fields without one (for example `port`, `secure_cookies`, `tls_port`) are not initialized by the struct. They are always assigned by `load_config`, so only build a `Config` by hand if you set them all (unclear: no code in this module guards against reading them unset).

#### `struct Config`
Holds all server settings. Created once in `main.cpp` by `load_config()` and then passed by reference to many modules (network, rooms, billing, mail, site, watchdog...). Only the fields that this module's code touches are described by the code; what each other module does with them is outside this part. Field by field, with the environment variable that fills it (see `load_config` below for defaults):

Database
- `database_url` (`DATABASE_URL`): connection string for PostgreSQL. Required.
- `database_timeout_seconds` (default 30): a query that takes longer gives up, so a hung database cannot hold the workers forever.
- `database_wait_seconds` (default 60): at start, wait this long for a database that restarts together with the server (for example after a PostgreSQL update).

Web server and public address
- `address`, `port`: where the HTTP server listens. The watchdog also uses them to ask `/api/health`.
- `public_url`: the public address of the site.
- `secure_cookies`: whether cookies get the secure flag.

Google sign-in
- `google_client_id`, `google_client_secret`: the OAuth credentials.
- `google_token_url`: where codes are exchanged.
- `google_keys_url`: where the keys that check players' Google ID tokens come from.

itch.io, for the [game jams](../backend-jams/part-1.md#itchio)
- `itch_url`: where the pages of itch.io are.

TLS and link ports
- `tls_certificate`, `tls_key`: files for TLS. Empty keeps the TLS port closed.
- `tls_port`: the TLS port.
- `webtransport_port`: UDP port for rooms in browsers (WebTransport). Same number as the TLS port unless set; 0 keeps it closed.
- `link_address`: the address of the game "link" server.
- `tcp_port`, `udp_port`: the link ports.
- `insecure_link`: hands out keys without TLS. Only for a developer's machine.
- `address_limit`: connections one address has at once on each port of players (HTTP and TLS, the link over TCP, WebTransport). Over HTTP the connections of this machine, like those of Caddy, aren't counted.
- `socket_quiet`: seconds after which a WebSocket that answers no ping is closed. It is asked after a third of them.
- `admin_second_step`: every admin must set up a second step (TOTP) before the admin side opens, and opening it and critical actions ask for the codes. Default true; tests turn all of it off.
- `secret_key_path`: the file with the key that locks the secrets in the database (`site_settings`, the node secrets in `network_members`, the admin authenticator secrets) (64 hex letters). Default `/etc/ansekai/secret.key`. Core only holds the path; `site::secrets::configure` reads the file.

Panel and site
- `login_enabled`: false closes signing in and signing up for the panel; sessions that are already open keep working.
- `site_limit`: requests per minute from one address to the site and the panel. Games have the limits their developers set.
- `auth_limit`: of those, how many may be sign-in, sign-up or send-a-code requests, because each hashes a password or sends mail.

Files and cache
- `storage_path`: folder for the Storage module's files. Empty means the backend's own `storage` folder.
- `cache_path`: folder for the disk cache. It is emptied at every start. Empty means the backend's `cache` folder.
- `cache_memory`: bytes of memory that the caches of all games on this server share.

Network of servers
- `network_key`: a join code. A new server joins with it at its first start, instead of waiting for the setup page.
- `node_name`: how the others reach this server. Empty means the host of the public URL.
- `gossip_address`, `gossip_port`: members watch each other over UDP here (gossip = members tell each other who is alive). Empty address means the link address.
- `peer_port`: members call this server over TCP and QUIC here. 0 leaves them HTTP only.
- `region`: where this server is. A new game picks a region and stays on a server of it.
- `insecure_network`: lets members talk over plain HTTP. Only for a developer's machine.
- `frontend_secret`: a secret that Caddy (the reverse proxy) and the panel of this machine send. Only a request that carries it can name its visitor or count as "this machine".
- `setup_token`: the setup asks for it when it is set. `install.sh` makes it and shows it to whoever installed the server; every user of the machine reaches the port of the panel, only that person knows this.
- `metrics_token`: a bearer token for `/metrics` (Prometheus). Empty lets only this machine in.

Timers (all in seconds, the tests make them short)
- `status_minute_seconds`: how long "a minute" of the status page is.
- `metrics_minute_seconds`: how long "a minute" of the graphs is.
- `keep_deleted_seconds`: how long the bytes of a deleted file stay on the disk, two days, so that a backup of the database from before still finds them.
- `file_check_seconds`: how often the files are compared with the database, once a day.
- `guest_sweep_seconds`: how often idle guest accounts are deleted.
- `rollout_check_seconds`: how often the main looks at its rollout.
- `update_empty_seconds`: an empty room on a server that is updating closes after this.

Releases and updates (paths on disk)
- `releases_path`: the release packages this server has. Members take them from here.
- `release_state_path`: what `release.sh` installed here (its manifest and the sequences it saw).
- `copies_path`: the locked copies of this server that `ansekai-backup` leaves for the members that keep them.
- `copy_token_path`: the token `ansekai-backup` writes while it reads the files of the store.
- `root_path`: where root says that this machine isn't the server now (`restoring`, `moved`).
- `life_check_seconds`: how often this server asks its own name whether it lives on another machine by now.
- `release_keys_path`: the list of release keys, signed with the root key.
- `root_key_path`, `office_path`, `office_check_seconds`: the public half of the root key, the file that counts what the main did with money, and how often a main asks the others.
- `update_path`: `release.sh` asks for an update here, and this server tells how many rooms are left.
- `os_updates_path`: `ansekai-os-check` writes how many security updates of the system wait here.
- `members_path`: the addresses of the other members. `ansekai-firewall` opens gossip and member calls to those addresses only.

ScyllaDB (the replicated database for usage and logs)
- `scylla_hosts`: empty keeps logs on this server and shares usage over the main of the network.
- `scylla_port`, `scylla_keyspace`, `scylla_replication` (copies of every row in each datacenter, 3 for a real cluster), `scylla_datacenter` (empty lets the driver pick).
- `scylla_user`, `scylla_password`: the login of the cluster; the one typed on the Network page counts before it. The user needs the right to make the keyspace and its tables.
- `scylla_ca`: PEM file of the certificate that signed the one of the cluster, it turns TLS on. Use a CA made for this cluster.

Mail
- `smtp_host` (empty sends no mail), `smtp_port`, `smtp_security` (`starttls`, `tls` or `none`), `smtp_username`, `smtp_password`, `mail_from`, `mail_reply_to` (empty leaves answers at the sender).
- `mail_test_server`: only for tests. The mail server that the mails of games go to under one name below `.test`, on this machine. `game_mail::configure` checks it (see [game_mail](../backend-game-mail/part-1.md#guardhpp-and-guardcpp-where-a-connection-may-go)).
- `ses_region`, `ses_key_id`, `ses_secret`, `ses_domain`, `ses_set`, `ses_queue`: Amazon SES for the mails of games from addresses of ours, like `name@ansekai.games`. The region, a key that may only send from this domain and read the queue, the domain, the configuration set and the address of the queue that tells what became of the mails. Only the main uses them, a node hands its mails to the main. All of them or none: with one missing these addresses are off. `deploy/ses.sh` makes everything in AWS and prints the lines (see [Addresses for games](../../../deploy/README.md#addresses-for-games)).
- `ses_url`: only for tests, their own server in the place of Amazon.

Paddle (the payment provider)
- `paddle_environment`: `sandbox` or `production`, the one in use until the admin picks one in the admin side.
- `paddle_api_url`: empty means the real API of the environment. Tests give a fake one.
- `paddle_sandbox`, `paddle_production`: one `PaddleAccount` each.
- `billing_usage_seconds` (default 600): how often the main looks for a month to charge.
- `billing_check_seconds` (default 3600): how often it asks Paddle itself, to find notifications that never arrived and subscriptions past their period. (The comment next to `spend_check_seconds` in the header holds this text by mistake; see Things that bite.)
- `billing_week_seconds` (default 7 days): how often the use above a plan is charged.
- `spend_check_seconds` (default 30): how often every server compares its games' use with their overage limits.

Operations page and costs
- `aws_access_key_id`, `aws_secret_access_key`: a key that can only read costs (`ce:GetCostAndUsage`). Empty leaves the EC2 costs off.
- `operations_url`: empty reaches GitHub, the stores and AWS. Tests give one fake server for all.
- `operations_seconds` (default 6 hours): how often the main looks at the stores.
- `costs_seconds` (default 24 hours): how often it asks AWS. Every ask costs a cent.
- `store_grace_seconds` (default 24 hours): a store that is behind longer than this raises an alert, because a store review takes a while.

#### `struct Config::PaddleAccount`
Nested struct. One Paddle account for one environment. Fields:
- `api_key`: empty leaves this environment off.
- `webhook_secret`: of the notification destination that calls `/api/billing/paddle`.
- `client_token`: for Paddle.js in the browser; it can only open checkouts.
- `prices`: a string `plan:interval:price_id` split by commas, like `studio:month:pri_01...`. Only for servers from before 1.25.0: the first start takes it into the database (`prices::take_over`), nothing reads it after that.
- `usage_product`: the product that use above a plan is charged under.
Two instances exist: `paddle_sandbox` (to try) and `paddle_production` (to sell). The admin switches between them.

#### `void load_env_file(const std::string &path)` (declaration)
Reads KEY=VALUE lines into the process environment. Real values win. A missing file is fine. Defined in `config.cpp`.

#### `Config load_config()` (declaration)
Reads the environment into a `Config`. Throws `std::runtime_error` when something required or invalid is found. Defined in `config.cpp`.

### `Ansekai/backend/include/ansekai/core/disk.hpp` — per-thread Tsunagi loop and a blocking wait for Kura calls

Includes `tsunagi/tsunagi.hpp` (the io_uring engine) and `kura/store.hpp` (the object store). Kura's functions never block: you pass a callback and a `tsunagi::Loop`, the call returns at once, and the loop later runs the callback. Normal threads (pool workers, tickers) want a plain "call and get the answer" style. This header gives that.

#### `tsunagi::Loop &thread_loop()` (declaration)
Returns the loop that belongs to the calling thread. Defined in `disk.cpp`.

#### `template <typename Value> std::expected<Value, kura::Error> wait_for(tsunagi::Loop &loop, const std::function<void(kura::Callback<Value>)> &call)`
Runs one Kura call and blocks the current thread until its answer comes.

- Parameters: `loop` is the loop the Kura call will use (normally `thread_loop()`). `call` is a function that receives a Kura callback and must start the Kura operation with it. `Value` is what the operation returns (use `void` for operations that only say done; then the callback type is `kura::DoneCallback` in the callers).
- Return: `std::expected<Value, kura::Error>`: the value on success, or the Kura error.
- How: it makes an empty `std::optional` called `result`, calls `call` with a small callback that fills `result`, creates a `tsunagi::Timer` that fires every 1 millisecond doing nothing, then loops `loop.wait()` until `result` has a value.
- Why the timer: the code comment says a post from another loop does not keep a loop awake, but a timer does. Without the timer, `loop.wait()` could sleep with nothing to wake it.
- Side effects: the thread is blocked and the loop runs. The timer is destroyed when the function returns. The wait has no timeout: if Kura never answers, it waits forever.
- Callers (checked with grep): `src/storage/storage.cpp` (opening the store, creating the bucket, counting, writing, removing, compacting objects). `src/cache/cache.cpp` also calls `wait_for` (removing objects, counting, writing, opening the store, creating the bucket).
- Tiny example:
```cpp
auto &loop = ansekai::core::thread_loop();
auto removed = ansekai::core::wait_for<void>(loop, [&](kura::DoneCallback done)
{
    store().remove(loop, kBucket, object, std::move(done));
});
if (!removed) { /* removed.error() is a kura::Error */ }
```
- Edge cases: the loop passed to `wait_for` must be the same loop the Kura call uses, and must belong to the calling thread, or the callback may run on a loop nobody is waiting on.

### `Ansekai/backend/include/ansekai/core/json.hpp` — reading JSON

nlohmann reads a text of any depth, but writing and copying a value calls itself once for each level, and the stack of a thread ends at some point. So a text is looked at before it becomes a value.

#### `kMaxJsonDepth`
64: lists and objects inside each other that a text may have. A value of a game goes 32 deep at most (`data::storable`), the rest is for what requests and calls between servers write around it.

#### `bool too_deep(std::string_view text, int depth = kMaxJsonDepth)`, `json parse_json(std::string_view text)`, `std::size_t text_size(const json &value)`, `json stored_json(std::string_view text)` (declarations)
Defined in `json.cpp`, see there. Use `parse_json` for everything that comes from outside: bodies, messages of sockets, answers of other servers, tokens. Use `stored_json` for values the server saved before.

### `Ansekai/backend/include/ansekai/core/ids.hpp` — what is an id

#### `bool is_uuid(std::string_view text)` (declaration)
Is the text an id as this server writes them, in small letters. Defined in `ids.cpp`. Every route checks the ids of a request with it.

### `Ansekai/backend/include/ansekai/core/crashes.hpp` — whose code ran when the server died

Code of games runs inside the server, so a fault that some code brings out ends the server for everyone. A loop comes back with the start and would bring it out again. So a process that dies writes down whose code ran on the thread that died, and the code of a game the server died with twice in a day rests on this server for a day, longer every time it happens again. Whatever the game changes, and no other game with the same code pays for it.

#### `kRests`, `struct Death`, `struct Rest`, `watch(path, build)`, `resting(game, account)`, `rests()`, `lift(game, account)` (declarations)
Defined in `crashes.cpp`, see there. `kRests` is what the owner of resting code hears. `main.cpp` calls `watch` at the start (`watch_deaths`). `plugins/vm.cpp`, `loops/loops.cpp` and `worlds/routes.cpp` ask `resting` before they run code or build a level. `network/network.cpp` shows `rests` to the admin and calls `lift`.

#### `class Running`
The code of a game runs on this thread while it lives. One inside another changes nothing.

### `Ansekai/backend/include/ansekai/core/text.hpp` — cutting a text

#### `std::string start_of(std::string_view text, std::size_t most)`
The first `most` bytes of a text at most, never half a letter: it goes back to the start of the letter that would be cut. JSON and the databases take only whole ones, a text of another server cut with `substr` can stop the whole answer it is in.

### `Ansekai/backend/include/ansekai/core/allowance.hpp` — time of shared threads

#### `class Allowance`
Time of shared threads that each key may take in a second. The key is a text like a game id. Waiting counts like work here: a thread that waits for the database is a thread nobody else has. Used by `src/loops/loops.cpp` and `src/rooms/rooms.cpp`, one `held_` in each host.
- `bool left(const std::string &key, int64_t a_second, bool waited = false, Clock::time_point now = Clock::now())`: is there time left for this key at `a_second` microseconds a second. `waited` says that this step had no turn for a while: it has twice the line, so a quiet one of a key gets its turn next to the busy ones. The time is an argument so a test can choose it.
- `void spend(const std::string &key, int64_t micros)`: a step of this key took a thread for this long.
- Private: `struct Account` (`taken`, the microseconds not paid back yet, and `at`, when that was last counted), a mutex, `accounts_` and `swept_`.

### `Ansekai/backend/include/ansekai/core/places.hpp` — places of connections

Declares who may hold how many connections. The servers of the ports that players reach (`src/http/server.cpp`, `src/link/server.cpp`, `src/webtransport/server.cpp`) each keep one `Places`.

#### `class Places`
Made with two numbers: `of_address`, the places of one address, and `total`, the places of all of them together. The counts live in a `std::shared_ptr<Place::Counts>`, so a place that outlives its `Places` still gives itself back safely.

#### `std::optional<Place> take(std::string_view ip, bool counted = true)` (declaration)
Takes a place for a connection, empty when there is none. With `counted` false the address isn't looked at, only the total: the HTTP server asks so for the connections of this machine. See the `.cpp` entry.

#### `class Places::Place`
One taken place. It can be moved and not copied, and its destructor gives the place back, so a connection that keeps it in its object can't forget to. Private: `counts_` (empty in one that was moved away) and `address_`.

#### `std::size_t descriptors_for_connections()` (declaration)
How many connections this process can have at once, from the descriptors the system gives it. The ports of HTTP and the one of the link take half of them each.

### `Ansekai/backend/include/ansekai/core/thread_pool.hpp` — class declaration of ThreadPool

Declares the class. Members: a mutex, a `std::condition_variable_any` (so it can wait with a stop token), a map `lanes_` from lane name to its group and its queue of jobs, a map `groups_` with what each group has queued and running, a deque `turns_` that lists each lane that has jobs once, the counter `queued_` of all queued jobs, the limits, and a vector of `std::jthread`.

#### `struct Lane`
Where a job waits: `name`, the lane it stands in line in, like one address, and `group`, the group the lane is of, like the game that address plays.

#### `struct PoolLimits`
How much one pool, one lane and one group may take. `queue` (default 256): jobs that wait. `lane`: waiting jobs of one lane. `group`: waiting jobs of one group, in all of its lanes. `running`: threads one group has at once. `lane_running`: threads one lane has at once. 0 in all but the first means no limit of its own.

#### `class ThreadPool`
Runs jobs that would block a network thread (database queries, disk, slow calls). Jobs wait in lanes, for example one lane per address of a game. Workers take one job from each lane in turn, so a lane with a flood of jobs waits behind its own jobs and not in front of the others. The lanes of a group share its part of the queue and of the threads: slow jobs of one game leave the other threads to everyone else. Used by: `src/http/server.cpp` and `src/link/server.cpp` (blocking routes), `src/loops/loops.cpp`, `src/rooms/rooms.cpp` (a `pool_` member), `src/plugins/routes.cpp` (background pool, 4 threads, queue 1024, lane limit 256), `src/rooms/remote_data.cpp` (waiting pool, 8 threads, queue 1024), `src/network/peers.cpp` and `src/webtransport/server.cpp` (calls of members).

#### `ThreadPool(unsigned threads, PoolLimits limits)` and `ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0)` (declarations)
Constructors. The second one makes a pool without limits for groups. Details in the `.cpp` entry.

#### `~ThreadPool()` (declaration)
Destructor. See the `.cpp` entry.

#### `bool submit(std::function<void()> job)`, `bool submit(const std::string &lane, job)` and `bool submit(const Lane &lane, job)`
Add a job. Return false if the queue, the lane or its group is full. The first form puts the job in the lane named `""` (the empty name), which has no group: such a job is of the server itself and has no limit but the one of the queue. The second one makes the lane a group of its own.

#### `void work(std::stop_token stop)` (private)
The loop each worker thread runs.

#### `next_turn()` and `let_go(const std::string &group)` (private)
`next_turn` finds the first lane in line that has a thread left, in its group too. `let_go` forgets a group that has no job any more. Both are called with the lock held.

#### Private members
`mutex_` protects everything below it. `ready_` wakes workers. `lanes_` holds a `Waiting` for each lane (its group and its jobs). `groups_` holds a `Group` for each group: `queued` and `running`. `running_` counts the jobs of each lane that are on a thread, only with a `lane_running` limit. `turns_` holds lane names in the order they get service. `queued_` is the total of jobs in all lanes. `limits_` are the `PoolLimits`. `threads_` holds the workers; it is declared last so it is destroyed first (the workers must stop before the data they use disappears).

### `Ansekai/backend/include/ansekai/core/watchdog.hpp` — declaration of the systemd watchdog

Includes `config.hpp` and `<stop_token>`. The header comment explains the idea: systemd restarts a server that hangs. While the server answers its own `/api/health`, it tells systemd it lives. The service file must set `WatchdogSec`; without it there is nobody to tell and `run` does nothing.

#### `void watchdog::run(std::stop_token stop, const Config &config)` (declaration)
In namespace `ansekai::core::watchdog`. Asks the server and tells systemd until the stop, on the current thread (so the caller starts it on its own thread). Called from `src/main.cpp`: `std::jthread watchdog_thread([&config](std::stop_token stop) { ansekai::core::watchdog::run(stop, config); });`.

### `Ansekai/backend/src/core/config.cpp` — reads the environment into Config

#### `constexpr const char *kGoogleTokenUrl` and `kGoogleKeysUrl`
Default Google URLs: `https://oauth2.googleapis.com/token` and `https://www.googleapis.com/oauth2/v3/certs`. Used as fallback for `google_token_url` and `google_keys_url`. Tests can override them with `GOOGLE_TOKEN_URL` and `GOOGLE_KEYS_URL` to point at a fake server.

#### `trim(std::string_view text)` (private, anonymous namespace)
Cuts spaces, tabs and carriage returns (`\r`) from both ends. Returns an empty view if the text is only whitespace. Returns a view into the same memory (no copy), so the original string must stay alive. Used only by `load_env_file`. The `\r` handling means files with Windows line endings still work.

#### `env_or(const char *name, const char *fallback)` (private)
Returns the environment variable `name` as a `std::string`, or `fallback` if the variable is not set or is empty. Note: an empty value counts as "not set", so you cannot set a setting to the empty string to override a non-empty default. Used for every setting in `load_config`.

#### `void load_env_file(const std::string &path)`
Reads a `.env` file line by line.
- A line is trimmed. Empty lines, lines that start with `#`, and lines with no `=` are skipped.
- The name is the trimmed text before the first `=`; the value is the trimmed text after it.
- If the value is at least 2 characters long and starts and ends with the same quote (`"` or `'`), the quotes are removed. There is no escape handling and no `export ` prefix handling (a line `export A=1` would make the name `export A`).
- It calls `::setenv(name, value, 0)`. The `0` means "do not overwrite": a variable already in the environment wins.
- A missing or unreadable file is silently fine (the `ifstream` just reads nothing).
- Side effect: changes the process environment. Do it before other threads start (setenv is not thread safe against readers). In `main.cpp` it runs first, with the path `ANSEKAI_SOURCE_DIR "/.env"`.
- Example: `ANSEKAI_PORT = "4100"` becomes `ANSEKAI_PORT=4100`.

#### `Config load_config()`
Builds a `Config` from the environment. Every setting is read with `env_or`, numbers are converted with `std::stoi`/`std::stoll`, and many are clamped with `std::max` so zero or negative values cannot break a timer. Throws `std::runtime_error` in these cases (see list below). `std::stoi` itself throws `std::invalid_argument` or `std::out_of_range` if a numeric variable is not a number; these are not turned into friendly messages here (the caller in `main.cpp` runs it inside a `try`).

Environment variable, default, and rule for each setting:

- `DATABASE_URL` -> `database_url`, no default, required (empty throws "DATABASE_URL is not set").
- `ANSEKAI_DATABASE_TIMEOUT` -> `database_timeout_seconds`, 30, at least 1.
- `ANSEKAI_DATABASE_WAIT` -> `database_wait_seconds`, 60, at least 0.
- `ANSEKAI_ADDRESS` -> `address`, `127.0.0.1`.
- `ANSEKAI_PORT` -> `port`, 4000.
- `ANSEKAI_PUBLIC_URL` -> `public_url`, `http://localhost:3000`.
- `ANSEKAI_SECURE_COOKIES` -> `secure_cookies`, true only if the text is exactly `true`.
- `GOOGLE_CLIENT_ID`, `GOOGLE_CLIENT_SECRET`, `GOOGLE_TOKEN_URL`, `GOOGLE_KEYS_URL`.
- `ITCH_URL` -> `itch_url`, `https://itch.io`. The tests point it at an itch.io of their own.
- `ANSEKAI_TLS_CERT`, `ANSEKAI_TLS_KEY` (empty), `ANSEKAI_TLS_PORT` (4443).
- `ANSEKAI_STATUS_MINUTE` 60, `ANSEKAI_METRICS_MINUTE` 60, `ANSEKAI_GUEST_SWEEP` 3600, `ANSEKAI_FILE_CHECK` 86400: all at least 1. `ANSEKAI_KEEP_DELETED` 172800: 0 lets the bytes of a deleted file go with the next sweep.
- `ANSEKAI_RELEASES_PATH` (`/opt/ansekai/releases`), `ANSEKAI_RELEASE_STATE` (`/var/lib/ansekai-release`), `ANSEKAI_COPIES_PATH` (`/var/backups/ansekai-out`), `ANSEKAI_RELEASE_KEYS` (`/etc/ansekai/release-keys.json`), `ANSEKAI_ROOT_KEY` (`/etc/ansekai/root.pub`), `ANSEKAI_OFFICE_FILE` (`/var/lib/ansekai/office.json`), `ANSEKAI_OFFICE_CHECK` (60), `ANSEKAI_UPDATE_PATH` (`/var/lib/ansekai/update`), `ANSEKAI_OS_UPDATES` (`/var/lib/ansekai/os-updates.json`), `ANSEKAI_MEMBERS_FILE` (`/var/lib/ansekai/members`).
- `ANSEKAI_UPDATE_EMPTY` 600 (at least 1), `ANSEKAI_ROLLOUT_CHECK` 15 (at least 1).
- `ANSEKAI_METRICS_TOKEN`, `ANSEKAI_FRONTEND_SECRET`: empty.
- `ANSEKAI_SETUP_TOKEN` -> `setup_token`, empty: the setup asks for no code then.
- `ANSEKAI_ADMIN_SECOND_STEP`: `admin_second_step` is true unless the text is exactly `false`. `ANSEKAI_SECRET_KEY_FILE` -> `secret_key_path`, `/etc/ansekai/secret.key`.
- `ANSEKAI_PEER_PORT` 4006.
- `ANSEKAI_WEBTRANSPORT_PORT`: default is the TLS port number, so it is read after `tls_port`. This ordering matters.
- `ANSEKAI_LINK_ADDRESS` `127.0.0.1`, `ANSEKAI_TCP_PORT` 4001, `ANSEKAI_UDP_PORT` 4002, `ANSEKAI_INSECURE_LINK` (true only if `true`).
- `ANSEKAI_ADDRESS_LIMIT` -> `address_limit`, 256, at least 1. `ANSEKAI_SOCKET_QUIET` -> `socket_quiet`, 90, at least 15 (the server looks every 5 s, a socket is always asked before it closes).
- `ANSEKAI_STORAGE_PATH`, `ANSEKAI_CACHE_PATH`: empty.
- `ANSEKAI_CACHE_MEMORY`: default `256`, in megabytes, multiplied by 1,000,000 (decimal megabytes, not 1,048,576) into `cache_memory` bytes. Read with `stoll`, no lower clamp.
- `ANSEKAI_LOGIN`: `login_enabled` is true unless the text is exactly `false`.
- `ANSEKAI_SITE_LIMIT` 3000 and `ANSEKAI_AUTH_LIMIT` 30: both at least 1.
- `ANSEKAI_NETWORK_KEY`, `ANSEKAI_NODE_NAME`: empty.
- `ANSEKAI_GOSSIP_ADDRESS`: default is `link_address`, so it is read after it. `ANSEKAI_GOSSIP_PORT` 4004.
- `ANSEKAI_REGION`: empty. `ANSEKAI_INSECURE_NETWORK`: true only if `true`.
- `ANSEKAI_SCYLLA_HOSTS` empty, `ANSEKAI_SCYLLA_PORT` 9042, `ANSEKAI_SCYLLA_KEYSPACE` `ansekai`, `ANSEKAI_SCYLLA_REPLICATION` 1 (no clamp), `ANSEKAI_SCYLLA_DATACENTER`, `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD`, `ANSEKAI_SCYLLA_CA` empty.
- `ANSEKAI_SMTP_HOST` empty, `ANSEKAI_SMTP_PORT` 587, `ANSEKAI_SMTP_SECURITY` `starttls`, `ANSEKAI_SMTP_USERNAME`, `ANSEKAI_SMTP_PASSWORD`, `ANSEKAI_MAIL_FROM` (`Ansekai <no-reply@ansekai.app>`), `ANSEKAI_MAIL_REPLY_TO`. `ANSEKAI_MAIL_TEST` empty, only the tests set it.
- `ANSEKAI_SES_REGION`, `ANSEKAI_SES_KEY_ID`, `ANSEKAI_SES_SECRET`, `ANSEKAI_SES_DOMAIN`, `ANSEKAI_SES_SET`, `ANSEKAI_SES_QUEUE`: empty. `ANSEKAI_SES_URL` empty, only the tests set it.
- `ANSEKAI_PADDLE_ENVIRONMENT` `sandbox`, `ANSEKAI_PADDLE_API_URL` empty.
- Paddle accounts (below).
- `ANSEKAI_BILLING_USAGE_EVERY` 600, `ANSEKAI_BILLING_CHECK_EVERY` 3600, `ANSEKAI_BILLING_WEEK` 604800, `ANSEKAI_SPEND_CHECK_EVERY` 30: all at least 1.
- `ANSEKAI_USAGE_DOLLARS_AN_HOUR` 20 (`usage_dollars_an_hour`, 1 to 1000000): how fast the use of one account on one server may grow in a network without ScyllaDB before the main asks the admin.
- `ANSEKAI_AWS_ACCESS_KEY_ID`, `ANSEKAI_AWS_SECRET_ACCESS_KEY`, `ANSEKAI_OPERATIONS_URL`: empty.
- `ANSEKAI_OPERATIONS_EVERY` 21600 (at least 1), `ANSEKAI_COSTS_EVERY` 86400 (at least 1), `ANSEKAI_STORE_GRACE` 86400 (at least 0).

The Paddle loop: for each of `SANDBOX` and `PRODUCTION` it fills a `PaddleAccount` with five fields (`API_KEY`, `WEBHOOK_SECRET`, `CLIENT_TOKEN`, `PRICES`, `USAGE_PRODUCT`). It first reads `ANSEKAI_PADDLE_<ENV>_<FIELD>`. If that is empty and this environment is the one named by `ANSEKAI_PADDLE_ENVIRONMENT`, it falls back to the unprefixed `ANSEKAI_PADDLE_<FIELD>`. So with `ANSEKAI_PADDLE_ENVIRONMENT=production`, `ANSEKAI_PADDLE_API_KEY` fills the production account only. `PRICES` is only there for a server that comes from a release before 1.25.0: billing takes it into the database once. The loop is a local lambda `read` inside the loop body.

Validation after reading (each throws `std::runtime_error`):
1. `smtp_security` must be `starttls`, `tls` or `none`.
2. `paddle_environment` must be `sandbox` or `production`.
3. `database_url` must not be empty.

Callers: only `src/main.cpp`, once, at startup.

### `Ansekai/backend/src/core/disk.cpp` — the per-thread loop

#### `tsunagi::Loop &thread_loop()`
Returns a `thread_local` `tsunagi::Loop` created with `{.entries = 64}` (the io_uring queue size) the first time this thread calls it, and the same loop on every later call from that thread. Why: pool threads and ticker threads have no loop of their own, and Kura needs one to reach the disk. Each thread gets its own, so no locking is needed. The loop is destroyed when the thread ends. A thread that never calls it pays nothing. Callers: `src/storage/storage.cpp`, `src/cache/cache.cpp`.

### `Ansekai/backend/src/core/json.cpp` — the reader

#### `too_deep(text, depth)`
Counts the brackets that are open, in one pass over the text and without making anything of it. Brackets inside a string don't count, and the letter after a backslash never ends one. True as soon as more than `depth` are open.

#### `parse_json(text)`
A text that is too deep gives a discarded value, like a broken one; it never throws. Callers check `is_object()` and answer 400 `invalid_request`, so for a client both are the same.

#### `text_size(value)`
The bytes of a value as text. A string that is no UTF-8 counts with its bad letters replaced: code of a game can cut a letter in half, and `dump()` without that would throw. The calls between servers write their bodies the same way.

#### `stored_json(text)`
Like `parse_json`, but a value that can't be read is null. One bad value doesn't take a whole list or a run of a plugin with it.

### `Ansekai/backend/src/core/ids.cpp` — the check

#### `is_uuid(text)`
36 characters, dashes at 8, 13, 18 and 23, digits and the small letters a to f elsewhere. PostgreSQL takes capitals for the same id, but what lives in memory, like loops, rooms, leases and keys of the cache, is found by its text. A second spelling would be a second one of them. Where an id may come in other letters, like from Luau code, `db::id` writes it small first.

### `Ansekai/backend/src/core/crashes.cpp` — the record of a death

The record is a file next to the folder of the files (`<storage path>.crashes`). Its first line is the build, each line after it is one death: the id of the game, the id of its account and 12 digits for the time in seconds, with a space between them. The line `--` (`kKnown`) ends the deaths a process knew of when it wrote the record, the ones behind it are new.

#### Constants
`kNear` = 24 hours: deaths this near to each other blame a game, one alone can be of something else that broke beside it. `kDeathsOfGame` = 2 and `kDeathsOfAccount` = 3: how many it takes. `kLongestRest` = 2: a rest of a day doubles twice at most, to four days. `kRemembered` = 7 days: older deaths are forgotten. `kLineSize`: a line always has the same length, so one `write` is enough. `kSignalStack` = 64 KB: the stack of the signal handler.

#### `struct Record` and `record()` (private)
The path, the build, the deaths, and the games and accounts that rest with the time their rest ends, under a `shared_mutex`. `any` is false while nobody rests, then a run of code asks for no mutex.

#### `write_line(signal, info, context)` (private)
The handler of SIGSEGV, SIGABRT, SIGBUS, SIGFPE and SIGILL. When code runs on this thread it puts the time into the line that is ready and writes it: the clock, one `write` and the signal again are all that is safe there. A signal that somebody sent from outside (`SI_USER`), like the watchdog of systemd, says nothing about the code and is written for nobody. Then it raises the signal itself; the handler is gone after its first call, so the process ends like before, with the same exit.

#### `give_stack()` (private)
A stack of its own for the handler, once for each thread that runs code: code that calls itself too deep dies without room on its own stack.

#### `write_record(kept)` (private)
Writes everything the record knows into a new file, with the line `--` at its end, puts it in the place of the old one and opens it for the handler.

#### `rest_after(times, needed)`, `rests_of(deaths, who, needed)`, `find_rests(kept)` (private)
Until when somebody rests who brought these deaths, 0 for not at all. The newest `needed` ones have to be less than `kNear` apart; every death more doubles the rest. `find_rests` does it for the games and for the accounts of the record.

#### `watch(path, build)`
Reads the record. One of another build is empty: that build may have mended what was broken. Deaths older than a week are forgotten, one with a time in the future counts as one of now and is written back like that. It works out which games and accounts rest, writes the record again and sets the handlers; a build with a sanitizer keeps the ones of the sanitizer. Gives every death it kept, `fresh` for those behind the last `--`: nobody heard of them yet. An account whose games brought three deaths rests with all of its games, also with one it makes later: a new game for every death gets nobody further.

#### `resting(game, account)`
Does the code of this game rest here, by itself or with its account. The account is empty for a room of a home that didn't say it.

#### `rests()`, `lift(game, account)`
What rests now, and the way out for one that isn't to blame: `lift` forgets the deaths of this game or this account and writes the record again, its code runs from then on. False when it doesn't rest.

#### `Running::Running(game, account)`, `~Running()`
Writes the line of this thread ahead, so the handler finds it ready, and marks that the thread works for this game: its code, the compiler with its code, its levels, and what the code left behind when it is freed. One inside of another changes nothing.

### `Ansekai/backend/src/core/text.cpp` — text that everyone takes

#### `letter_size(text, index)` (private)
How many bytes the UTF-8 letter at `index` takes (1 to 4), 0 when the bytes there aren't one. It checks the pattern of the first byte, that enough bytes are left, that each one after it starts with the bits `10`, that the letter isn't written in more bytes than it needs (`kSmallest`), and that it is neither above U+10FFFF nor a surrogate (U+D800 to U+DFFF).

#### `readable(text)`
Code gives any bytes, and the databases and JSON take only UTF-8, the databases without a zero byte. So every byte that is no letter and every zero byte becomes the replacement sign (`EF BF BD`). One bad byte gives one sign: a long blob of them gets three times as long, a caller with a limit cuts it before and after. Used by `logs::write` and, for errors and log lines of code, by `plugins/vm.cpp`.

### `Ansekai/backend/src/core/allowance.cpp` — paying the time back

#### `kMostOwed = 3` and `kForgetAfter = 1 minute`
A key owes three seconds of its time at most, so one very slow step doesn't stop a game for long. A key nobody asked for in a minute is forgotten.

#### `Allowance::left(key, a_second, waited, now)`
Under the mutex: pays back what the time since the last ask is worth (`passed * a_second`), keeps `taken` between 0 and `kMostOwed * a_second`, and returns whether `taken` is below one second of the key, or below two for a step that `waited`. So a key can take its whole second at once and waits after that; what a waiting step takes above the line is paid back like the rest, all steps of a key together take no more in the long run. Once a minute it forgets the keys that weren't asked for.

#### `Allowance::spend(key, micros)`
Adds the time of a step to `taken`. Only `left` makes an account, so a key that was forgotten meanwhile owes nothing.

### `Ansekai/backend/src/core/places.cpp` — counting the connections

#### `kFewDescriptors = 1024` and `kMostConnections = 500000`
A limit of descriptors up to the first one is used whole, and all connections together are never more than the second one.

#### `struct Places::Place::Counts`
What all places of one `Places` share: a `mutex`, `of` (taken places by address) and `taken` (all of them). An address with no place is not in the map, so the map only grows with the addresses that are connected.

#### `Places::take(ip, counted)`
Asks `limits::source_of` for whom the address counts (an IPv4 address inside IPv6 is the IPv4 one, an IPv6 address is its /64). Under the mutex: no place when `taken` reached the total, none when the address has its share; else both counts go up and a `Place` comes back. The connections of an address that isn't counted only add to `taken`.

#### `Places::Place::give_back()` (private)
Lowers both counts and forgets an address without a place. The destructor and the move assignment call it; a place that was moved away does nothing.

#### `std::size_t descriptors_for_connections()`
Reads `RLIMIT_NOFILE`. Without a limit it is `kMostConnections`, a limit up to `kFewDescriptors` is used whole (a developer's machine or a test), above it 80% of the limit, at most `kMostConnections`: files and the connections of the database need descriptors too. The service gets 1048576 from its unit file. Callers: the constructor of `http::Server` and `link::Server::run`, each takes half of it.

### `Ansekai/backend/src/core/thread_pool.cpp` — the pool with lanes

#### `ThreadPool::ThreadPool(threads, limits)` and `ThreadPool(threads, queue_limit, lane_limit)`
Stores the `PoolLimits` and starts `threads` `std::jthread`s that each run `work`. The second one fills the limits from two numbers, without a limit for groups. Example: `ThreadPool pool(4, 1024, 256)` is 4 workers, at most 1024 waiting jobs, at most 256 of them in one lane; a `lane_limit` of 0 lets one lane fill the queue.

#### `ThreadPool::~ThreadPool()`
Calls `threads_.clear()`. Destroying a `std::jthread` requests stop and joins it, so the destructor waits for the running jobs. The header says it "drops the queued ones". Reading `work`: a worker waits with `ready_.wait(lock, stop, pred)`. When stop is requested, the wait returns the value of the predicate (is there a lane that may run a job). So a worker that wakes with such a job still queued returns true and takes it, and only leaves when there is none. That means queued jobs may still run during shutdown (unclear: the exact behavior depends on the standard library; the comment in the header says they are dropped). Do not rely on either.

#### `bool ThreadPool::submit(std::function<void()> job)` and `submit(const std::string &lane, job)`
Both call the form with a `Lane`: the first one with an empty name and no group, the second one with the name as the lane and as its group.

#### `bool ThreadPool::submit(const Lane &lane, std::function<void()> job)`
Adds a job to a lane of a group.
- Under the mutex: return false if `queued_` reached `limits_.queue`, if the lane has `limits_.lane` waiting jobs, or if the group has `limits_.group` of them (the empty lane isn't held by the second one, a lane without a group not by the last one). The counts are read before anything is created, so a refused submit leaves no empty lane behind.
- If the lane was empty, remember its group and push its name on `turns_` (it gets a place in the round).
- Push the job, count it in the group and in `queued_`.
- After releasing the lock, `ready_.notify_one()` wakes one worker. Return true.
- A `false` return means the caller must handle overload (for example answer "busy" to a client). The job is not run and not kept.
- Example: `pool.submit({address, game_id}, [=]{ ... })`.

#### `ThreadPool::next_turn()` (private)
Walks `turns_` and returns the first lane that may run now: it has fewer jobs on a thread than `lane_running`, and its group fewer than `running` (no such limit, the empty lane and a lane without a group always pass). A lane at a limit keeps its place in line and is passed over.

#### `ThreadPool::let_go(const std::string &group)` (private)
Removes a group with nothing queued and nothing running, so `groups_` doesn't grow with every address that ever came.

#### `void ThreadPool::work(std::stop_token stop)`
The body of each worker thread.
1. Wait until `next_turn` finds a lane, or stop. If stop and there is none, return.
2. Take that lane out of `turns_`, take its first job, count it from queued to running in its group, and in `running_` with a `lane_running` limit. If the lane is now empty, erase it from `lanes_`; otherwise push the lane name to the back of `turns_`. This gives round-robin fairness: each lane gets one job per turn.
3. Release the lock and run the job inside `try`/`catch (const std::exception&)`. An exception is printed to `std::cerr` ("a job failed: ...") and the worker continues. Only `std::exception` is caught: any other thrown type would escape the thread and end the process (`std::terminate`).
4. Destroy the job (`job = nullptr`), so what it held is gone before its place is; then take the lock, lower `running` of the group, `let_go`, and lower the count of the lane. This thread looks for the next job itself right after, so a job that waited for this place of its lane or group needs no other wake-up.
The job runs without the lock held, so jobs can call `submit` on the same pool.

### `Ansekai/backend/src/core/watchdog.cpp` — the systemd watchdog

#### `constexpr long kAskSeconds = 10`
How long one health ask may take. A server that takes longer is treated as hung.

#### `constexpr std::chrono::minutes kStartAtMost(5)`
For up to 5 minutes after start, before the first successful answer, systemd is told "alive" even if the server does not answer yet, because migrations and first connections can take longer than systemd waits.

#### `ignore(char *, size_t size, size_t count, void *)` (private)
A curl write callback that throws the response body away and returns the byte count (so curl thinks it was all handled).

#### `bool answers(const std::string &url)` (private)
Does a GET with libcurl on `url` with a timeout of `kAskSeconds`, `CURLOPT_NOSIGNAL` (needed in threads) and the `ignore` callback. Returns true if the transfer worked (`CURLE_OK`). The HTTP status does not matter: a 503 from a server whose database is down still counts, because restarting would not help. Only a connect failure or timeout is false. It makes a new curl handle each time (freed by a `unique_ptr` with `curl_easy_cleanup`). It assumes `curl_global_init` was already called (main does it before starting the watchdog thread). If `curl_easy_init` returned null, the setopt calls would be on a null handle (unclear: no check in the code).

#### `void notify(const std::string &socket_path, const char *message)` (private)
A hand-written `sd_notify`, so the server does not need libsystemd. Builds a `sockaddr_un` for `socket_path`; returns silently if the path is empty or too long. If the path starts with `@` it is changed to a NUL byte (Linux abstract socket). Opens a `SOCK_DGRAM` unix socket, sends the message with `sendto` (`MSG_NOSIGNAL`), closes it. Errors are ignored. The address length is `offsetof(sun_path) + socket_path.size()`, which is right for abstract names.

#### `void watchdog::run(std::stop_token stop, const Config &config)`
- Reads `NOTIFY_SOCKET` and `WATCHDOG_USEC` from the environment (systemd sets them when `WatchdogSec` is in the service). If either is missing or the number is not above zero, it returns at once: no watchdog.
- Interval `every` = `WATCHDOG_USEC / 3`: three asks fit in the time systemd gives, so one slow answer does not cause a restart.
- Builds the URL `http://<host>:<port>/api/health`. Host rules: empty or `0.0.0.0` becomes `127.0.0.1`; `::` becomes `[::1]`; any other address that contains `:` and does not already start with `[` is wrapped in brackets (an IPv6 literal).
- Prints "watchdog of systemd every N s" to `std::cerr`.
- Loop (do/while): ask with `answers`. If it answered, remember `answered = true` and send `WATCHDOG=1`. Else, if it has never answered and less than 5 minutes passed since the start, still send `WATCHDOG=1`. Otherwise print "the server didn't answer its own /api/health, ..." and send nothing, so systemd's timer runs out and it restarts the service. Then wait `every` using `condition_variable_any::wait_for` with the stop token; the predicate is `stop.stop_requested()`, so a stop ends the loop at once and a timeout asks again.
- Note: after the first answer, any later failure stops the heartbeats (no grace period).
- The route it asks, `/api/health`, is registered in `src/site/alerts.cpp` (`router.add("GET", "/api/health", health, RouteMode::Blocking)`); that code mentions it uses a shorter timeout so systemd is answered in time.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kGoogleTokenUrl` | `https://oauth2.googleapis.com/token` | Default `google_token_url` |
| `kGoogleKeysUrl` | `https://www.googleapis.com/oauth2/v3/certs` | Default `google_keys_url` |
| `kAskSeconds` | 10 | Health ask timeout in the watchdog |
| `kStartAtMost` | 5 minutes | Grace for a server that has not answered yet |
| Watchdog interval | `WATCHDOG_USEC / 3` | How often it asks and notifies |
| `thread_loop` entries | 64 | io_uring queue size of each thread's loop |
| `wait_for` timer | 1 ms | Keeps the loop awake |
| `PoolLimits` | queue 256, lane 0, group 0, running 0, lane_running 0 | Defaults; 0 is no limit of its own |
| `kMostOwed` | 3 | Seconds of its time a key of an `Allowance` owes at most |
| `kForgetAfter` | 1 min | A key of an `Allowance` nobody asks for is forgotten |
| `kFewDescriptors` | 1024 | A limit of descriptors up to this is used whole |
| `kMostConnections` | 500000 | Connections of the process at most, above `kFewDescriptors` 80% of the descriptors; HTTP and the link take half each |
| `cache_memory` | MB x 1,000,000 | Default 256 MB |
| Env defaults for ports | port 4000, tls 4443, tcp 4001, udp 4002, gossip 4004, peer 4006, scylla 9042, smtp 587 | See `load_config` |
| Minimum clamps | most timers at least 1 s; `socket_quiet` at least 15 s; `database_wait_seconds` and `store_grace_seconds` at least 0 | Stops zero timers |

All env names and defaults are listed in the `load_config` entry above.

## Things that bite

- `load_env_file` must come before `load_config` and before any other thread starts (it uses `setenv`).
- The `.env` file never overrides a variable that is already in the environment.
- `env_or` treats an empty value as unset, so empty cannot override a non-empty default (for example `ANSEKAI_MAIL_FROM=`).
- Boolean settings are exact string matches: `ANSEKAI_SECURE_COOKIES`, `ANSEKAI_INSECURE_LINK` and `ANSEKAI_INSECURE_NETWORK` are true only for `true`; `ANSEKAI_LOGIN` is false only for `false`. `TRUE`, `1` and `yes` do not work. `ANSEKAI_ADMIN_SECOND_STEP` is false only for `false`.
- A non-numeric value in a numeric variable makes `std::stoi` throw (not a friendly message).
- Read order inside `load_config` matters: `webtransport_port` defaults to `tls_port`, `gossip_address` defaults to `link_address`, and the Paddle accounts depend on `paddle_environment`.
- Some `Config` fields have no default in the struct (`port`, `tls_port`, `secure_cookies`...). Never build a `Config` by hand without setting them.
- In `config.hpp`, a comment is misplaced: the line for `spend_check_seconds` ends with a second comment "How often it asks Paddle itself..." that actually describes `billing_check_seconds`. Do not trust the text on that line.
- `wait_for` has no timeout and blocks its thread. Do not call it on a network/loop thread that must stay responsive; use it on pool or ticker threads. Its `loop` must be the calling thread's own loop (`thread_loop()`).
- `ThreadPool::submit` returning false is normal under load; callers must handle it.
- Only `std::exception` is caught in `ThreadPool::work`. Other thrown types kill the process.
- A job must not wait on another job of the same pool unless there are enough threads: with all workers blocked, nothing runs (a normal pool dead-lock).
- Shutdown behavior for queued jobs is not exactly what the header comment says (see the destructor entry).
- The watchdog stops sending heartbeats on the first failed ask after the server answered once. A very slow database can therefore cause a restart if `/api/health` takes longer than 10 s.
- `watchdog::run` blocks its thread until stop; always start it on its own `std::jthread`.

## How to change it

1. **Add a new setting.** In `include/ansekai/core/config.hpp` add a field to `Config` (give it a default if it is not set in `load_config`). In `src/core/config.cpp`, inside `load_config`, add `config.my_setting = env_or("ANSEKAI_MY_SETTING", "default");` with `std::stoi` and a `std::max` clamp for numbers, and a check at the end if some values are invalid (throw `std::runtime_error`). If it must come from a deploy, also add the variable to the install/deploy scripts (outside this module). Use the field from code through the `Config` reference you already get.
2. **Add a new Paddle field per environment.** Add it to `Config::PaddleAccount`, then add one line `account->new_field = read("NEW_FIELD");` in the loop in `load_config`. The env names become `ANSEKAI_PADDLE_SANDBOX_NEW_FIELD`, `ANSEKAI_PADDLE_PRODUCTION_NEW_FIELD` and the unprefixed fallback.
3. **Use a thread pool for slow work.** Create `ansekai::core::ThreadPool pool(threads, queue_limit, lane_limit);` (look at `src/plugins/routes.cpp` `background()` for a static example), or give it a `PoolLimits` when one game may only have some of the threads (`src/link/server.cpp`). Submit with a lane such as the game id: `if (!pool.submit(game_id, job)) { /* answer "busy" */ }`, or with `Lane{address, game_id}` when many clients share a game. Keep jobs short and let them catch their own errors.
4. **Call Kura from a normal thread.** `auto &loop = ansekai::core::thread_loop();` then `auto result = ansekai::core::wait_for<T>(loop, [&](kura::Callback<T> done){ store.op(loop, ..., std::move(done)); });` and check `result` for an error. Follow `src/storage/storage.cpp`.
5. **Change how the watchdog behaves.** Edit `src/core/watchdog.cpp`: the grace time is `kStartAtMost`, the ask timeout is `kAskSeconds`, the URL is built in `run`, and the decision (notify or not) is in the `do` body. Remember systemd only cares if `WatchdogSec` is set in the service file.
