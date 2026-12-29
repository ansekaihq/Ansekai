# 1. What is Ansekai?

Source for this page: [README.md](../../../README.md) of the Ansekai repository, [docs/cluster.md](../../../docs/cluster.md), [docs/rooms.md](../../../docs/rooms.md) and the `ARCHITECTURE.md` files of the backend modules.

## The problem, in kitchen words

Imagine you make a small game with a friend. The game runs on the phone of the player. That is fine until you want any of these:

- the player to **sign in**, so their progress is not lost when they change phones
- the progress to be **saved somewhere** that is not the phone
- two players to **play together** at the same time
- the game to **stop cheaters**: if the phone decides "I hit the other player", a hacked phone can lie
- a **leaderboard**, a shop, a chat, a file the player uploaded

All of these need a computer that is always on, that you control, and that every player can reach over the internet. That computer, plus the program that runs on it, is called the **backend** (the "back" part of the game, the part players never see). A **server** is just such a computer, or the program on it.

Building a backend is a lot of work: accounts, passwords, databases, security, rooms, payments, scaling to many players. Many game makers do not want to do that. They want to rent or install a ready one.

**Ansekai is that ready backend.** The restaurant comparison: instead of building your own kitchen, buying pots and hiring cooks, you walk into a kitchen that already exists, bring your recipe (your game rules), and start cooking.

## What Ansekai is, exactly

From the README: "A backend for games, with a web panel to run it."

It is two big programs plus helpers:

1. **The server**, written in C++. It listens for game clients (the games on phones and computers) and does the work. Folder: `Ansekai/backend`.
2. **The panel and the site**, written with Next.js (a tool for building web sites with React). The panel is the web page where a game maker creates games and changes settings. Folder: `Ansekai/frontend`.

It runs for real at ansekai.dev, and "anyone may run it on their own servers" (README). The version in the code at the time of writing is 1.25.0 (`project(ansekai VERSION 1.25.0 ...)` in `backend/CMakeLists.txt`).

## Who are the people around it?

It helps to know three kinds of people, because the code talks about them all the time:

| Person | Who they are | Example |
| --- | --- | --- |
| **Admin** | The person who runs an Ansekai installation (the one who installs the server) | The owner of ansekai.dev |
| **Developer** (also called the game owner, the "account") | A game maker who uses an Ansekai installation to run their game | The person who made Inkpop |
| **Player** | A person playing a game that was made by a developer | Someone drawing in Inkpop on a phone |

Three different sign-in systems exist for them. Admins and developers sign in to the panel (module `auth`, accounts, in the main database). Players sign in inside the game (module `players`, with an email and password, Google, or as a guest). Do not mix these two up. The code keeps them apart: a **developer account** is a row in a `users` table of the main database, a **player** is a row of one game.

## What can a game do with Ansekai?

The README lists it in one sentence. Here it is split into pieces (each piece is a "module" of a game, see the glossary). Next to each is the folder of the code that does it.

| Feature | What it means in plain words | Code |
| --- | --- | --- |
| Sign-in | Email and password, Google, or guest. Tokens to prove who you are | `backend/src/players` |
| Player Data | A save file for each player, stored on the server | `backend/src/data` |
| Realtime Database | A tree of values (like `config/version`) that clients can watch live: when it changes, everybody who watches is told | `backend/src/realtime` |
| Plugins | Small programs in the language **Luau**, written by the developer, that run on the server when a client asks, when an event happens, or on a timer | `backend/src/plugins` |
| Loops | A Luau program that stays alive and runs a fixed number of times per second (like a game's heartbeat), for example a world that never sleeps | `backend/src/loops` |
| Rooms | A live match. Players join it, the server runs the rules in Luau, many times per second | `backend/src/rooms` |
| Matching | Putting waiting players in a line and grouping them into new rooms | `backend/src/rooms/matching.cpp` |
| Physics | The server can simulate real physics (Jolt for 3D, Box2D for 2D) inside loops, plugins and rooms | `backend/src/plugins/physics*.cpp`, [docs/physics.md](../../../docs/physics.md) |
| Worlds and Sync | A level file the server uses to check player moves, so cheating is caught. Objects can be synced between players (called AnsekaiSync) | `backend/src/worlds`, [docs/worlds.md](../../../docs/worlds.md) |
| Files (Storage) | Players and games upload and download files | `backend/src/storage` (uses Kura) |
| Cache | Fast temporary storage, in memory and on disk | `backend/src/cache` |
| Mail | Codes for a forgotten password or a new email, and mails the developer designs, sent to players from the developer's own mail address or from one Ansekai gives the game | `backend/src/game_mail` |
| Content | Texts in many languages and remote config (settings you can change without a new game version) | `backend/src/content` |
| Billing, plans, usage | Plans the admin makes, like Studio and Live beside the free Solo, counting what a game uses, prices | `backend/src/billing`, `usage`, `limits` |
| Many servers | One installation can be a network of servers in many regions | `backend/src/network`, [docs/cluster.md](../../../docs/cluster.md) |
| AI assistants | A remote MCP endpoint at `/mcp` so AI assistants can use the panel; OAuth 2.1 behind it. The docs alone at `/mcp/docs`, for everybody | `backend/src/mcp`, `backend/src/oauth` |

A game talks to all of this "through one SDK on HTTP, WebSocket, WebTransport, TCP or UDP" (README). Those five words are five ways to send data over the internet. File 2 explains why there are so many.

## What Ansekai is not

- It is not a game engine. It does not draw anything. Unity and Godot do that.
- It is not Tsunagi. The README of Ansekai says the server "is C++ on Tsunagi". Tsunagi only moves bytes (network and files). It does not know what a room or a plugin is. Rooms, HTTP rules, plugins and game logic all live in Ansekai (see `Tsunagi/src/ARCHITECTURE.md`: "HTTP, rooms, plugins and game logic live there, not here").
- It does not run your game's graphics or client code. Only server code, written in Luau, runs on it.

## Why so many languages?

You will meet several languages in the project. This is normal. Each is used where it fits:

| Language | Used for | Where |
| --- | --- | --- |
| C++ (C++23 for the server and the engine, C++20 for the native SDK) | The server, the engine, the object store, the native SDK | `backend`, `Tsunagi`, `Kura`, `SDKs/native` |
| TypeScript / React / Next.js | The panel, the site, the docs site, the web SDK | `frontend`, `Docs`, `SDKs/web` |
| Luau | Game code that runs on the server (plugins, loops, rooms) | written by developers; example `Inkpop/server` |
| GDScript | Godot games | `Inkpop`, `SDKs/godot/demo` |
| C# | The Unity SDK | `SDKs/unity` |
| Python | The end to end tests, and the training scripts of Sasayaki | `backend/tests/e2e`, `Sasayaki` |
| Bash | Install and release scripts | `deploy` |
| SQL and CQL | The databases: PostgreSQL (SQL) and ScyllaDB (CQL) | `backend/migrations`, `backend/cql` |

## Licenses

From the README: the server, the panel and the site are AGPL-3.0. The SDKs and the CLI are MIT, so games that ship them keep their own code closed. The documentation text is CC BY 4.0. Tsunagi and Kura are Apache-2.0.

## Where to go next

Read [02-big-picture.md](02-big-picture.md) to see how the parts fit.
