-- Content is a module with settings like the others, it answers only over HTTP and the docs say why
UPDATE docs SET body = replace(body,
    'Every module answers on every connection. The settings of a module say which one it wants, and the SDK moves there by itself.',
    'Every module answers on every connection but Content, which only answers over HTTP, see [Content](content#why-http). The settings of a module say which one it wants, and the SDK moves there by itself.')
WHERE slug = 'connections';

UPDATE docs SET body = replace(body,
    'Every module has a **Rate limit** and an **Access** tab in its settings.',
    'Every module has a **Rate limit** and an **Access** tab in its settings, Content too.')
WHERE slug = 'limits-and-access';

UPDATE docs SET body = replace(body, E'\n## AI assistants\n', $md$
## Why HTTP

Content is the one module that only answers over HTTP, over HTTPS on a live server. A game asks for it once, at its start, and the answer carries an `ETag`. The next start sends that tag back and the server answers `304` with nothing more when the version is the same, so most starts cost one small request and no download. That cache is part of HTTP itself: a WebSocket, TCP or UDP would hold a connection open for one answer and have to build the same cache again. The settings of Content show no choice of connection for that reason, and a client can't open a socket or a link for it.

## Settings

The gear next to the title opens the settings of the module, the same as every other one:

| Tab | What it does |
| --- | --- |
| Connection | **SDK access**: off, game clients get `sdk_disabled` and only the panel and server code reach Content. The connection is always HTTP |
| Security | HTTPS on the port of your server, with a quantum safe key exchange when the client supports it |
| Rate limit | Rules of how many requests an address or every address together may send in a window, and how long one is blocked after it, see [Rate limits and access](limits-and-access) |
| Access | Lists of addresses that may reach it, or may not |

A game that never touched them has the defaults of every module: HTTP, SDK access on, no rules and no lists. A normal game asks once at its start, a rule of a few requests a minute per address is plenty.

## What is public

Every player reads Content with the game key alone, before signing in, because a game needs its texts on its first screen. The game key ships inside the game, so treat everything here as public: no passwords, keys of other services or anything a player must not see. Keep those in [Player Data](player-data) with the Server rule or in server code.

## AI assistants
$md$)
WHERE slug = 'content';
