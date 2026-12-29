# backend-site: module index

Read this page first. It tells you what the `site` module is, who uses it, and which part file to open for which question. The detail (every function, constant and route) is in the two part files. The design view (flows, threads, failure, tests) is in [`ARCHITECTURE.md`](../../../backend/src/site/ARCHITECTURE.md).

## What this module is, in plain words

**Ansekai** is a game backend you can host yourself: accounts, games, rooms, plugins, storage. **Tsunagi** is the io_uring network engine under it. The `site` module is everything that is about the **website and the admin side** of Ansekai itself, not about the games.

Words you need:

- **main**: the one server that has the website, the admin side and the database of accounts. It is the boss of the network.
- **node**: any other server of the network. It runs games but has no site. It tells the main what it sees.
- **member**: a main or a node (a row of `network_members`).
- **admin**: an account with `is_admin`. The admin side lives behind a hidden path.
- **home**: the member that runs one game.
- **gossip**: how members tell each other "I am alive".
- **gate**: the function every request passes first; it decides if this server answers it at all.

What the module does:

- Keeps a **memory copy of the site settings** (`Settings`) so a request never waits for the database.
- Has the **gate**, the first-run **setup wizard**, and the admin settings routes (`site.cpp`).
- Sends **alerts** about server problems to the admins by e-mail, Telegram and Discord (`alerts.cpp`).
- Sends **notifications** about one developer account (balance low, top-up...) to that developer, and runs the **Telegram bot** that links a chat to an account (`notify.cpp`).
- Records that someone **accepted the terms** (`legal.cpp`).
- Stores the **docs pages** that the admin writes and the public reads (`docs.cpp`), and searches them for AI assistants (`docs_search.cpp`).
- Keeps the **scenes behind the headline** of the landing, and the videos and pictures an admin adds to them (`hero.cpp`).
- Counts the **numbers strip** of the landing page (`numbers.cpp`) and the **status page** with outages (`status.cpp`).
- Gives the admin an **observation page** (`observe.cpp`), an **accounts list** with suspend, ban and gift plan (`users.cpp`), a **waiting list** for sign-ups (`pre_registrations.cpp`), a **plan request** form (`plan_requests.cpp`), and an **Operations page** with SDK store versions and the AWS bill (`operations.cpp`).

## Where it sits in the system

```
 browser (landing, panel, docs site)      outside watchers      other members (nodes)
          |                                     |                      |
          v                                     v                      v
      HTTP Router  --- site::gate (first) ---> routes of this module <---+
                                                    |
   +------------------------------------------------+------------------+
   |            |            |             |             |              |
 auth        billing      network       mail          db / scylla    outside:
 (admin_of,  (give_plan,  (gossip,      (alert and    (site_settings, Telegram, Discord,
  tokens)     cancel,      homes,        notice        status_days,    GitHub, npm, Godot,
              notify)      regions)      mails)        docs, ...)      AWS Cost Explorer
```

Who calls it:

- `src/main.cpp` starts it: `site::set_second_step_required`, `secrets::configure`, `secrets::seal_stored`, `site::load`, `alerts::configure`, `operations::configure`, `router.set_gate(site::gate)`, all `add_*_routes`, then `critical::check_routes` and `router.set_guard(critical::guard)`, and four threads (`operations::run`, `alerts::run`, `site::run_status`, `notify::run_telegram`).
- `auth/routes.cpp` uses `legal`, `pre_register`, `pre_register_google`, `pre_registration_state`, `turned_away`, `close_request`, `is_local`.
- `billing/billing.cpp` uses `legal`, `notify::tell/clear/settings_of`, `alerts::raise/tell`.
- Many modules call `site::settings()` and `site::load()`. `storage/routes.cpp` calls `site::gate`. `metrics/metrics.cpp` uses `is_local`. `rooms/remote_data.cpp` and `data/leases.cpp` raise alerts.

What it calls: `auth` (users, passwords, `request_user`), `billing` (`give_plan`, `cancel_plan`), `rooms::network` and `network` (gossip, homes, regions, signed calls), `mail`, `db`, `scylla`, `storage` (the file store holds the files of the scenes), `http` (the router, the limiter, request counts, `parse_range`), `games`, `loops`, `players`, and the outside world through libcurl.

## Files, contents, links

| File | What it holds | Where |
|---|---|---|
| `include/ansekai/site/alerts.hpp` | public face of alerts: `configure`, `raise`, `clear`, `tell`, `started`, `stopping`, `run`, `add_routes` | [part 1](part-1.md#includeansekaisitealertshpp--public-face-of-the-alerts-module) |
| `include/ansekai/site/legal.hpp` | `kTermsVersion`, `accepted_terms`, `record_acceptance` | [part 1](part-1.md#includeansekaisitelegalhpp--terms-acceptance) |
| `include/ansekai/site/notify.hpp` | event name constants, `settings_of`, `tell`, `clear`, `run_telegram`, `add_routes` | [part 1](part-1.md#includeansekaisitenotifyhpp--notifications-for-developers) |
| `include/ansekai/site/operations.hpp` | `configure`, `run`, `add_routes` of Operations | [part 1](part-1.md#includeansekaisiteoperationshpp--the-operations-admin-page) |
| `include/ansekai/site/site.hpp` | `struct Settings` and every function declared for the site | [part 1](part-1.md#includeansekaisitesitehpp--settings-of-the-server-and-the-rest-of-the-site-api) |
| `src/site/legal.cpp` | bodies of the terms helpers | [part 1](part-1.md#srcsitelegalcpp--bodies-of-the-legal-helpers) |
| `src/site/observe.cpp` | `GET /api/admin/observe` | [part 1](part-1.md#srcsiteobservecpp--the-admin-observation-page) |
| `src/site/numbers.cpp` | numbers strip, `count_numbers`, `admin_games` | [part 1](part-1.md#srcsitenumberscpp--the-live-numbers-of-the-landing) |
| `include/ansekai/site/hero.hpp`, `src/site/hero.cpp` | the scenes behind the headline of the landing: `read`, `load`, `shown`, uploads and downloads of their files | [part 1](part-1.md#includeansekaisiteherohpp-and-srcsiteherocpp-the-scenes-behind-the-headline-of-the-landing) |
| `src/site/docs.cpp` | docs pages in the database, eight routes | [part 1](part-1.md#srcsitedocscpp--docs-pages-stored-in-the-database) |
| `include/ansekai/site/docs_search.hpp`, `src/site/docs_search.cpp` | the search over the docs: `parts_of`, `below`, `Index`, `current` | [part 1](part-1.md#srcsitedocs_searchcpp--the-search-over-the-docs) |
| `src/site/notify.cpp` | developer notifications and the Telegram bot | [part 1](part-1.md#srcsitenotifycpp--notifications-and-the-telegram-bot) |
| `src/site/alerts.cpp` | server problems to admins, `/api/health` | [part 1](part-1.md#srcsitealertscpp--problems-of-the-servers-to-the-admins) |
| `include/ansekai/site/secrets.hpp`, `src/site/secrets.cpp` | secrets of `site_settings`, `network_members.secret` and admin authenticator secrets locked with AES-256-GCM (`configure`, `seal`, `open`, `seal_alerts`, `open_alerts`, `seal_stored`), and keys made from it for one purpose (`derived`) | [part 1](part-1.md#includeansekaisitesecretshpp-and-srcsitesecretscpp--secrets-locked-in-the-database) |
| `include/ansekai/site/aws.hpp`, `src/site/aws.cpp` | `Key`, `Call`, `signed_headers`: calls to AWS signed with Signature Version 4, for Cost Explorer and Amazon SES | [part 2](part-2.md#includeansekaisiteawshpp-and-srcsiteawscpp-calls-to-aws-that-are-signed) |
| `include/ansekai/site/critical.hpp`, `src/site/critical.cpp` | opening the admin side, the table of critical actions with their words, and the guard that holds them until their code comes: `describe`, `in_quotes`, `check_routes`, `guard`, `locked_state`, `add_routes`, `renew_code` | [part 2](part-2.md#includeansekaisitecriticalhpp-and-srcsitecriticalcpp-the-gate-of-the-admin-side) |
| `src/site/operations.cpp` | store versions, AWS costs, servers list | [part 2](part-2.md#srcsiteoperationscpp--the-operations-page-store-versions-aws-costs-servers) |
| `src/site/plan_requests.cpp` | accounts ask the admin for a plan | [part 2](part-2.md#srcsiteplan_requestscpp--accounts-ask-the-admin-for-a-plan) |
| `src/site/pre_registrations.cpp` | the sign-up waiting list | [part 2](part-2.md#srcsitepre_registrationscpp--the-waiting-list) |
| `src/site/site.cpp` | settings in memory, the gate, setup wizard, admin settings | [part 2](part-2.md#srcsitesitecpp--settings-in-memory-the-gate-setup-and-admin-settings) |
| `src/site/status.cpp` | status page and the minute check | [part 2](part-2.md#srcsitestatuscpp--the-status-page-and-the-minute-check) |
| `src/site/users.cpp` | accounts list, hold, gift, cancel plan | [part 2](part-2.md#srcsiteuserscpp--accounts-on-the-admin-side) |

Also in part 1: [settings, constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). Part 2 has the same three: [limits](part-2.md#settings-constants-and-limits), [things that bite](part-2.md#things-that-bite), [how to change it](part-2.md#how-to-change-it).

There are no CSS files in this module.

## Key concepts

- **Memory copy of settings.** The table `site_settings` has one row. `site::load(database)` copies it into a `shared_ptr<const Settings>`. Readers call `site::settings()`. After you write the table you must call `load`.
- **Hidden admin path.** Admin routes answer 404 (never 401/403) unless the request carries the secret path in the `X-Ansekai-Admin` header and the user is an admin. The check is `admin_of(request)`. An admin without a second step gets 404 as well until it sets TOTP up; `admin_before_second_step` is the one check that still lets it in, for the setup routes.
- **The open admin side.** `admin_of` also wants that this session opened the admin side: with the password, a code of the app and a code by mail, for 8 hours. Until then it is 404 everywhere but `GET /api/admin/state`, which says what to give.
- **Critical actions.** One table in `critical.cpp` has every POST route of the admin side. A critical one asks for all three again, and its code opens this one request.
- **The gate.** `site::gate` is set on the router. It does the flood limit, cross-site cookie block, the node rules and the "private site" rules before any handler runs.
- **Local.** A request is "local" only if it comes from loopback and the frontend proved itself with its secret (`is_local`). The setup wizard needs it, and also the setup code of `install.sh` when `ANSEKAI_SETUP_TOKEN` is set.
- **Alert life cycle.** `raise` (starts), `clear` (ends), `tell` (once). Nodes send them to the main; the main tells the admins at once, again every 30 minutes, and once when over.
- **Notification channels.** Each developer chooses e-mail and Telegram per event (`balance_low`, `spend_fast`, `topup`, `regions_stopped`, `game_stopped`). `once` plus `clear` keeps an event quiet until the condition ends.
- **Scene.** A picture and its video behind the headline of the landing. The list is in `site_settings.hero`, the files of added ones are rows of `hero_files` with their bytes in the bucket `site`.
- **Status minutes.** The main checks each region once a minute and writes `status_days` and `incidents`.
- **Admin only blocking routes.** Most handlers are `RouteMode::Blocking`: they may use the database and curl.

## Reading order for a newcomer

1. This page.
2. [`ARCHITECTURE.md`](../../../backend/src/site/ARCHITECTURE.md), to see the parts and the flows.
3. [Part 2](part-2.md), section `site.cpp`: settings, `admin_of`, `gate`. Everything else leans on these.
4. [Part 1](part-1.md), `site.hpp` (the `Settings` struct) and `alerts.cpp`.
5. [Part 1](part-1.md), `notify.cpp`, `docs.cpp`, `docs_search.cpp`, `numbers.cpp`, `hero.cpp`, `observe.cpp`, `legal.cpp`.
6. [Part 2](part-2.md), `status.cpp`, `users.cpp`, `pre_registrations.cpp`, `plan_requests.cpp`.
7. [Part 2](part-2.md), `operations.cpp` last; it is the longest and the most separate.
8. The "things that bite" and "how to change it" sections of both parts before you edit anything.
