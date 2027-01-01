# Ansekai guide

Turkish: [README.tr.md](README.tr.md).

This is the reading guide of Ansekai: the game backend server (C++ with Tsunagi and Kura), the Next.js panel, the command line tool, the deploy scripts and the docs folder. The SDK repos sit inside it under `SDKs/` as their own nested repos. Each module has a folder with an index page (`README.md`) and part files that explain every symbol in plain words, in English (`en/`) and in Turkish (`tr/`). The system-level view of each module is in its `ARCHITECTURE.md` file.

## Modules

### Server (backend, C++)

| Module | English | Türkçe | Architecture | What it is |
|---|---|---|---|---|
| `backend-root` | [en](en/backend-root/README.md) | [tr](tr/backend-root/README.md) | [EN](../backend/ARCHITECTURE.md) / [TR](../backend/ARCHITECTURE.tr.md) | Build files and the server entry point (main.cpp). |
| `backend-core` | [en](en/backend-core/README.md) | [tr](tr/backend-core/README.md) | [EN](../backend/src/core/ARCHITECTURE.md) / [TR](../backend/src/core/ARCHITECTURE.tr.md) | Shared basics: config, ids, errors, utilities. |
| `backend-http` | [en](en/backend-http/README.md) | [tr](tr/backend-http/README.md) | [EN](../backend/src/http/ARCHITECTURE.md) / [TR](../backend/src/http/ARCHITECTURE.tr.md) | HTTP server, routing and WebSocket handling. |
| `backend-network` | [en](en/backend-network/README.md) | [tr](tr/backend-network/README.md) | [EN](../backend/src/network/ARCHITECTURE.md) / [TR](../backend/src/network/ARCHITECTURE.tr.md) | Listeners, connections and the glue to Tsunagi. |
| `backend-tls` | [en](en/backend-tls/README.md) | [tr](tr/backend-tls/README.md) | [EN](../backend/src/tls/ARCHITECTURE.md) / [TR](../backend/src/tls/ARCHITECTURE.tr.md) | TLS with the post quantum key exchange. |
| `backend-webtransport` | [en](en/backend-webtransport/README.md) | [tr](tr/backend-webtransport/README.md) | [EN](../backend/src/webtransport/ARCHITECTURE.md) / [TR](../backend/src/webtransport/ARCHITECTURE.tr.md) | WebTransport over QUIC and HTTP/3. |
| `backend-wire` | [en](en/backend-wire/README.md) | [tr](tr/backend-wire/README.md) | [EN](../backend/src/wire/ARCHITECTURE.md) / [TR](../backend/src/wire/ARCHITECTURE.tr.md) | The binary wire formats and their codecs. |
| `backend-link` | [en](en/backend-link/README.md) | [tr](tr/backend-link/README.md) | [EN](../backend/src/link/ARCHITECTURE.md) / [TR](../backend/src/link/ARCHITECTURE.tr.md) | Module links over TCP and UDP with sealed packets. |
| `backend-db` | [en](en/backend-db/README.md) | [tr](tr/backend-db/README.md) | [EN](../backend/src/db/ARCHITECTURE.md) / [TR](../backend/src/db/ARCHITECTURE.tr.md) | The PostgreSQL door. |
| `backend-migrations` | [en](en/backend-migrations/README.md) | [tr](tr/backend-migrations/README.md) | [EN](../backend/migrations/ARCHITECTURE.md) / [TR](../backend/migrations/ARCHITECTURE.tr.md) | The append-only SQL migrations. |
| `backend-scylla` | [en](en/backend-scylla/README.md) | [tr](tr/backend-scylla/README.md) | [EN](../backend/src/scylla/ARCHITECTURE.md) / [TR](../backend/src/scylla/ARCHITECTURE.tr.md) | ScyllaDB access for usage and logs. |
| `backend-auth` | [en](en/backend-auth/README.md) | [tr](tr/backend-auth/README.md) | [EN](../backend/src/auth/ARCHITECTURE.md) / [TR](../backend/src/auth/ARCHITECTURE.tr.md) | Accounts, sessions, tokens and sign in. |
| `backend-oauth` | [en](en/backend-oauth/README.md) | [tr](tr/backend-oauth/README.md) | [EN](../backend/src/oauth/ARCHITECTURE.md) / [TR](../backend/src/oauth/ARCHITECTURE.tr.md) | General OAuth 2.1 and consent. |
| `backend-mcp` | [en](en/backend-mcp/README.md) | [tr](tr/backend-mcp/README.md) | [EN](../backend/src/mcp/ARCHITECTURE.md) / [TR](../backend/src/mcp/ARCHITECTURE.tr.md) | The remote MCP endpoint. |
| `backend-games` | [en](en/backend-games/README.md) | [tr](tr/backend-games/README.md) | [EN](../backend/src/games/ARCHITECTURE.md) / [TR](../backend/src/games/ARCHITECTURE.tr.md) | Games, their keys and settings. |
| `backend-players` | [en](en/backend-players/README.md) | [tr](tr/backend-players/README.md) | [EN](../backend/src/players/ARCHITECTURE.md) / [TR](../backend/src/players/ARCHITECTURE.tr.md) | Player accounts and profiles of a game. |
| `backend-data` | [en](en/backend-data/README.md) | [tr](tr/backend-data/README.md) | [EN](../backend/src/data/ARCHITECTURE.md) / [TR](../backend/src/data/ARCHITECTURE.tr.md) | Player data and cloud saves. |
| `backend-realtime` | [en](en/backend-realtime/README.md) | [tr](tr/backend-realtime/README.md) | [EN](../backend/src/realtime/ARCHITECTURE.md) / [TR](../backend/src/realtime/ARCHITECTURE.tr.md) | The Realtime Database and subscriptions. |
| `backend-rooms` | [en](en/backend-rooms/README.md) | [tr](tr/backend-rooms/README.md) | [EN](../backend/src/rooms/ARCHITECTURE.md) / [TR](../backend/src/rooms/ARCHITECTURE.tr.md) | Rooms, matching and remote rooms. |
| `backend-worlds` | [en](en/backend-worlds/README.md) | [tr](tr/backend-worlds/README.md) | [EN](../backend/src/worlds/ARCHITECTURE.md) / [TR](../backend/src/worlds/ARCHITECTURE.tr.md) | Worlds, physics sync and anti cheat checks. |
| `backend-loops` | [en](en/backend-loops/README.md) | [tr](tr/backend-loops/README.md) | [EN](../backend/src/loops/ARCHITECTURE.md) / [TR](../backend/src/loops/ARCHITECTURE.tr.md) | Server loops that run Luau on a tick. |
| `backend-plugins` | [en](en/backend-plugins/README.md) | [tr](tr/backend-plugins/README.md) | [EN](../backend/src/plugins/ARCHITECTURE.md) / [TR](../backend/src/plugins/ARCHITECTURE.tr.md) | Luau plugins in a fresh sandbox per run. |
| `backend-jams` | [en](en/backend-jams/README.md) | [tr](tr/backend-jams/README.md) | [EN](../backend/src/jams/ARCHITECTURE.md) / [TR](../backend/src/jams/ARCHITECTURE.tr.md) | Game jams: one more game with higher limits for participants. |
| `backend-kumi` | [en](en/backend-kumi/README.md) | [tr](tr/backend-kumi/README.md) | [EN](../backend/src/kumi/ARCHITECTURE.md) / [TR](../backend/src/kumi/ARCHITECTURE.tr.md) | Kumi, the visual scripting layer. |
| `backend-content` | [en](en/backend-content/README.md) | [tr](tr/backend-content/README.md) | [EN](../backend/src/content/ARCHITECTURE.md) / [TR](../backend/src/content/ARCHITECTURE.tr.md) | Texts in many languages and remote config. |
| `backend-cache` | [en](en/backend-cache/README.md) | [tr](tr/backend-cache/README.md) | [EN](../backend/src/cache/ARCHITECTURE.md) / [TR](../backend/src/cache/ARCHITECTURE.tr.md) | The hybrid cache with memory and disk tiers. |
| `backend-storage` | [en](en/backend-storage/README.md) | [tr](tr/backend-storage/README.md) | [EN](../backend/src/storage/ARCHITECTURE.md) / [TR](../backend/src/storage/ARCHITECTURE.tr.md) | Files, uploads, downloads and the trash sweep. |
| `backend-limits` | [en](en/backend-limits/README.md) | [tr](tr/backend-limits/README.md) | [EN](../backend/src/limits/ARCHITECTURE.md) / [TR](../backend/src/limits/ARCHITECTURE.tr.md) | Rate limits and plan limits. |
| `backend-office` | [en](en/backend-office/README.md) | [tr](tr/backend-office/README.md) | [EN](../backend/src/office/ARCHITECTURE.md) / [TR](../backend/src/office/ARCHITECTURE.tr.md) | Which machine is the main, one that comes back out of a copy, and the log of changes to take back a mistake. |
| `backend-usage` | [en](en/backend-usage/README.md) | [tr](tr/backend-usage/README.md) | [EN](../backend/src/usage/ARCHITECTURE.md) / [TR](../backend/src/usage/ARCHITECTURE.tr.md) | Usage counting per node and account. |
| `backend-billing` | [en](en/backend-billing/README.md) | [tr](tr/backend-billing/README.md) | [EN](../backend/src/billing/ARCHITECTURE.md) / [TR](../backend/src/billing/ARCHITECTURE.tr.md) | Plans, balance and payments. |
| `backend-logs` | [en](en/backend-logs/README.md) | [tr](tr/backend-logs/README.md) | [EN](../backend/src/logs/ARCHITECTURE.md) / [TR](../backend/src/logs/ARCHITECTURE.tr.md) | The log keeper and its retention. |
| `backend-metrics` | [en](en/backend-metrics/README.md) | [tr](tr/backend-metrics/README.md) | [EN](../backend/src/metrics/ARCHITECTURE.md) / [TR](../backend/src/metrics/ARCHITECTURE.tr.md) | Metrics of the server. |
| `backend-mail` | [en](en/backend-mail/README.md) | [tr](tr/backend-mail/README.md) | [EN](../backend/src/mail/ARCHITECTURE.md) / [TR](../backend/src/mail/ARCHITECTURE.tr.md) | Sending and templating email. |
| `backend-game-mail` | [en](en/backend-game-mail/README.md) | [tr](tr/backend-game-mail/README.md) | [EN](../backend/src/game_mail/ARCHITECTURE.md) / [TR](../backend/src/game_mail/ARCHITECTURE.tr.md) | The mails of games to their players, through the mail accounts of developers. |
| `backend-site` | [en](en/backend-site/README.md) | [tr](tr/backend-site/README.md) | [EN](../backend/src/site/ARCHITECTURE.md) / [TR](../backend/src/site/ARCHITECTURE.tr.md) | The landing, setup and site settings the server holds. |
| `backend-tests` | [en](en/backend-tests/README.md) | [tr](tr/backend-tests/README.md) | [EN](../backend/tests/ARCHITECTURE.md) / [TR](../backend/tests/ARCHITECTURE.tr.md) | The unit, end to end and fuzz tests. |

### Panel (frontend, Next.js)

| Module | English | Türkçe | Architecture | What it is |
|---|---|---|---|---|
| `frontend-root` | [en](en/frontend-root/README.md) | [tr](tr/frontend-root/README.md) | [EN](../frontend/ARCHITECTURE.md) / [TR](../frontend/ARCHITECTURE.tr.md) | Index of the panel and its root files. |
| `frontend-lib` | [en](en/frontend-lib/README.md) | [tr](tr/frontend-lib/README.md) | [EN](../frontend/src/lib/ARCHITECTURE.md) / [TR](../frontend/src/lib/ARCHITECTURE.tr.md) | Shared client code and API helpers. |
| `frontend-jams` | [en](en/frontend-jams/README.md) | [tr](tr/frontend-jams/README.md) | [EN](../frontend/src/app/dashboard/jams/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/jams/ARCHITECTURE.tr.md) | Game jams on the landing, in the panel and for the admin. |
| `frontend-kumi` | [en](en/frontend-kumi/README.md) | [tr](tr/frontend-kumi/README.md) | [EN](../frontend/src/lib/kumi/ARCHITECTURE.md) / [TR](../frontend/src/lib/kumi/ARCHITECTURE.tr.md) | The Kumi editor and compiler in the panel. |
| `frontend-app-root` | [en](en/frontend-app-root/README.md) | [tr](tr/frontend-app-root/README.md) | [EN](../frontend/src/app/ARCHITECTURE.md) / [TR](../frontend/src/app/ARCHITECTURE.tr.md) | The landing page and the root files of app/. |
| `frontend-app-small` | [en](en/frontend-app-small/README.md) | [tr](tr/frontend-app-small/README.md) | [EN](../frontend/src/app/ARCHITECTURE-small.md) / [TR](../frontend/src/app/ARCHITECTURE-small.tr.md) | The small route folders of the web app: consent page, engine pages, comparisons, guides, legal pages, sitemap. |
| `frontend-app-login` | [en](en/frontend-app-login/README.md) | [tr](tr/frontend-app-login/README.md) | [EN](../frontend/src/app/login/ARCHITECTURE.md) / [TR](../frontend/src/app/login/ARCHITECTURE.tr.md) | The sign in page. |
| `frontend-app-setup` | [en](en/frontend-app-setup/README.md) | [tr](tr/frontend-app-setup/README.md) | [EN](../frontend/src/app/setup/ARCHITECTURE.md) / [TR](../frontend/src/app/setup/ARCHITECTURE.tr.md) | The setup wizard. |
| `frontend-app-admin` | [en](en/frontend-app-admin/README.md) | [tr](tr/frontend-app-admin/README.md) | [EN](../frontend/src/app/%5Badmin%5D/ARCHITECTURE.md) / [TR](../frontend/src/app/%5Badmin%5D/ARCHITECTURE.tr.md) | The hidden admin area. |
| `frontend-components-site` | [en](en/frontend-components-site/README.md) | [tr](tr/frontend-components-site/README.md) | [EN](../frontend/src/components/site/ARCHITECTURE.md) / [TR](../frontend/src/components/site/ARCHITECTURE.tr.md) | Components of the landing site and of the error pages. |
| `frontend-components-notifications` | [en](en/frontend-components-notifications/README.md) | [tr](tr/frontend-components-notifications/README.md) | [EN](../frontend/src/components/notifications/ARCHITECTURE.md) / [TR](../frontend/src/components/notifications/ARCHITECTURE.tr.md) | The notifications drawer. |
| `frontend-components-small` | [en](en/frontend-components-small/README.md) | [tr](tr/frontend-components-small/README.md) | [EN](../frontend/src/components/ARCHITECTURE-small.md) / [TR](../frontend/src/components/ARCHITECTURE-small.tr.md) | The small shared components, and the look of the engine pages, comparisons and guides. |
| `frontend-dashboard-root` | [en](en/frontend-dashboard-root/README.md) | [tr](tr/frontend-dashboard-root/README.md) | [EN](../frontend/src/app/dashboard/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/ARCHITECTURE.tr.md) | The dashboard shell and game list. |
| `frontend-dashboard-account` | [en](en/frontend-dashboard-account/README.md) | [tr](tr/frontend-dashboard-account/README.md) | [EN](../frontend/src/app/dashboard/account/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/account/ARCHITECTURE.tr.md) | Account settings. |
| `frontend-dashboard-balance` | [en](en/frontend-dashboard-balance/README.md) | [tr](tr/frontend-dashboard-balance/README.md) | [EN](../frontend/src/app/dashboard/balance/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/balance/ARCHITECTURE.tr.md) | Balance and payments page. |
| `frontend-dashboard-costs` | [en](en/frontend-dashboard-costs/README.md) | [tr](tr/frontend-dashboard-costs/README.md) | [EN](../frontend/src/app/dashboard/costs/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/costs/ARCHITECTURE.tr.md) | What games and services cost, day by day. |
| `frontend-dashboard-plans` | [en](en/frontend-dashboard-plans/README.md) | [tr](tr/frontend-dashboard-plans/README.md) | [EN](../frontend/src/app/dashboard/plans/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/plans/ARCHITECTURE.tr.md) | The plans page. |
| `frontend-dashboard-game-root` | [en](en/frontend-dashboard-game-root/README.md) | [tr](tr/frontend-dashboard-game-root/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.tr.md) | The shell of one game in the panel. |
| `frontend-dashboard-game-auth` | [en](en/frontend-dashboard-game-auth/README.md) | [tr](tr/frontend-dashboard-game-auth/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.tr.md) | Game page: sign in methods. |
| `frontend-dashboard-game-cache` | [en](en/frontend-dashboard-game-cache/README.md) | [tr](tr/frontend-dashboard-game-cache/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/cache/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/cache/ARCHITECTURE.tr.md) | Game page: cache. |
| `frontend-dashboard-game-content` | [en](en/frontend-dashboard-game-content/README.md) | [tr](tr/frontend-dashboard-game-content/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/content/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/content/ARCHITECTURE.tr.md) | Game page: texts and remote config. |
| `frontend-dashboard-game-data` | [en](en/frontend-dashboard-game-data/README.md) | [tr](tr/frontend-dashboard-game-data/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.tr.md) | Game page: player data. |
| `frontend-dashboard-game-down` | [en](en/frontend-dashboard-game-down/README.md) | [tr](tr/frontend-dashboard-game-down/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/down/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/down/ARCHITECTURE.tr.md) | Game page: down state and stops. |
| `frontend-dashboard-game-loops` | [en](en/frontend-dashboard-game-loops/README.md) | [tr](tr/frontend-dashboard-game-loops/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.tr.md) | Game page: loops. |
| `frontend-dashboard-game-mail` | [en](en/frontend-dashboard-game-mail/README.md) | [tr](tr/frontend-dashboard-game-mail/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.tr.md) | Game page: mail templates and their editor. |
| `frontend-dashboard-game-plugins` | [en](en/frontend-dashboard-game-plugins/README.md) | [tr](tr/frontend-dashboard-game-plugins/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.tr.md) | Game page: plugins. |
| `frontend-dashboard-game-realtime` | [en](en/frontend-dashboard-game-realtime/README.md) | [tr](tr/frontend-dashboard-game-realtime/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/realtime/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/realtime/ARCHITECTURE.tr.md) | Game page: Realtime Database. |
| `frontend-dashboard-game-rooms` | [en](en/frontend-dashboard-game-rooms/README.md) | [tr](tr/frontend-dashboard-game-rooms/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.tr.md) | Game page: rooms and regions. |
| `frontend-dashboard-game-sdk` | [en](en/frontend-dashboard-game-sdk/README.md) | [tr](tr/frontend-dashboard-game-sdk/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.tr.md) | Game page: SDK switches and keys. |
| `frontend-dashboard-game-settings` | [en](en/frontend-dashboard-game-settings/README.md) | [tr](tr/frontend-dashboard-game-settings/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/settings/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/settings/ARCHITECTURE.tr.md) | Game page: settings, with the mail addresses. |
| `frontend-dashboard-game-stats` | [en](en/frontend-dashboard-game-stats/README.md) | [tr](tr/frontend-dashboard-game-stats/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/stats/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/stats/ARCHITECTURE.tr.md) | Game page: statistics. |
| `frontend-dashboard-game-storage` | [en](en/frontend-dashboard-game-storage/README.md) | [tr](tr/frontend-dashboard-game-storage/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/storage/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/storage/ARCHITECTURE.tr.md) | Game page: files. |
| `frontend-dashboard-game-worlds` | [en](en/frontend-dashboard-game-worlds/README.md) | [tr](tr/frontend-dashboard-game-worlds/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.tr.md) | Game page: worlds and physics sync. |

### Tools and operations

| Module | English | Türkçe | Architecture | What it is |
|---|---|---|---|---|
| `cli` | [en](en/cli/README.md) | [tr](tr/cli/README.md) | [EN](../SDKs/cli/ARCHITECTURE.md) / [TR](../SDKs/cli/ARCHITECTURE.tr.md) | The `ansekai` command line tool. |
| `deploy` | [en](en/deploy/README.md) | [tr](tr/deploy/README.md) | [EN](../deploy/ARCHITECTURE.md) / [TR](../deploy/ARCHITECTURE.tr.md) | install.sh, the Caddy setup and releases. |
| `docs-folder` | [en](en/docs-folder/README.md) | [tr](tr/docs-folder/README.md) | [EN](../docs/ARCHITECTURE.md) / [TR](../docs/ARCHITECTURE.tr.md) | The `docs/` folder and its design notes. |

## Reading order

1. [00-overview, English](en/00-overview/README.md) and [Turkish](tr/00-overview/README.md): the system in one picture, read it first.
2. `backend-root`, `backend-core`, `backend-http`, `backend-network`: how the server starts and takes a request.
3. `backend-db`, `backend-migrations`, `backend-auth`, `backend-games`, `backend-players`: the base every game stands on.
4. The feature modules you care about (`backend-realtime`, `backend-rooms`, `backend-worlds`, `backend-plugins`, `backend-storage`...).
5. `frontend-root`, then the page of the panel that shows the feature.
6. `backend-tests`, `deploy`, `cli`, and the [threat model](../THREAT_MODEL.md).

## Contributing

To change something, read [CONTRIBUTING.md](../CONTRIBUTING.md) first; it also says how to keep this guide up to date.
