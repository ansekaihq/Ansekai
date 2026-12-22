# Ansekai overview: the whole project, explained from zero

Turkish version: [../../tr/00-overview/README.md](../../tr/00-overview/README.md).

This folder explains the whole project to a complete beginner. You do not need to know what a "backend", an "io_uring" or a "Luau" is. Every hard word is explained the first time it shows up, and the [glossary](05-glossary.md) lists all of them in one place.

Everything here was checked against the real code, the README files and the `ARCHITECTURE.md` files of each folder. Where a fact comes from a file, the file is named, so you can open it and check. Where something was not verified, the text says so.

## Reading order

Read the files in this order. Each one builds on the one before it.

| # | File | What you get from it | Time |
| --- | --- | --- | --- |
| 1 | [01-what-is-ansekai.md](01-what-is-ansekai.md) | What problem Ansekai solves, who uses it, what it can do | 10 min |
| 2 | [02-big-picture.md](02-big-picture.md) | The parts (servers, panel, SDKs, engine, object store) and how they fit, with pictures | 20 min |
| 3 | [03-a-request-from-start-to-finish.md](03-a-request-from-start-to-finish.md) | One player action followed through every layer | 20 min |
| 4 | [04-repos-and-folders-map.md](04-repos-and-folders-map.md) | Every repository and folder, what lives there, links to the detailed guides | 15 min |
| 5 | [05-glossary.md](05-glossary.md) | Every term in alphabetical groups. Keep it open while reading | look up |
| 6 | [06-how-to-build-run-test.md](06-how-to-build-run-test.md) | The real commands to build, run and test each part | 15 min |
| 7 | [07-how-to-read-the-code-without-AI.md](07-how-to-read-the-code-without-AI.md) | A step by step path through the source, from the smallest files up | 10 min |

If you only have ten minutes, read file 1 and the first two pictures of file 2.

## The rest of the guide

This `00-overview` folder is the front door. The detailed guides sit next to it, one folder per piece of code, for example [backend-rooms](../backend-rooms/README.md) or [backend-players](../backend-players/README.md). Each of those folders has a `README.md` (index) and `part-N.md` files (function by function notes). File 4 of this folder lists every one of them. The same guide exists in Turkish under `guide/tr`.

The other repositories keep their guides inside themselves (`Tsunagi/guide`, `Kura/guide`, `Docs/guide`, `Sasayaki/guide`, `Inkpop/guide` and `guide` folders of each SDK). File 4 links to those as well.

## One sentence per part

- **Ansekai**: a backend for games. Game makers use it so they do not have to build their own servers.
- **Tsunagi**: the engine that moves bytes over the network and the disk, fast. Ansekai is built on it.
- **Kura**: a small object store (like a tiny S3) built on Tsunagi. Ansekai keeps files in it.
- **The panel**: the website where a game maker manages their games.
- **The SDKs**: libraries a game puts inside itself to talk to Ansekai (native C/C++, web, Godot, Unity).
- **Docs**: the public documentation website.
- **Sasayaki**: a small AI model that completes Luau code (training scripts only; no Ansekai code calls it yet, see file 4).
- **Inkpop**: a real draw-and-guess game made with Godot, used as a showcase and as the example in file 3.
