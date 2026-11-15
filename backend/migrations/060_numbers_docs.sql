-- The admin side page tells where the numbers and the games of the landing come from, and how often the heartbeat goes, a text the admin changed by hand stays as it is
UPDATE docs SET
    body = replace(replace(replace(body,
        $old$| Landing page | Every text of the landing page in every language, and which sections show |$old$,
        $new$| Landing page | Every text of the landing page in every language, which sections show, and which games of this server it shows |$new$),
        $old$it calls that address every few seconds, a service like Healthchecks or Better Stack warns you when the calls stop.$old$,
        $new$it calls that address every minute, a service like Healthchecks or Better Stack warns you when the calls stop.$new$),
        $old$## Heartbeat$old$,
        $new$## Numbers of the landing

The strip under the title of the landing is counted too, the landing page only gives the words around the numbers:

| Number | Where it comes from |
| --- | --- |
| Players online right now | Every client with a live connection, a WebSocket, a WebTransport session, or a TCP or UDP session of a module, on every member |
| Matches in the last 24 hours | The rooms that opened in the last day, for the games of every member |
| Games live | The games that are ready and not deleted |
| Uptime over 90 days | The same uptime as the status card |

Every minute the main counts its own and asks each member that is alive for its numbers, so they are at most a minute old. A member that doesn't answer is left out of that minute. The first minute after the main starts shows a dash.

## Games on the landing

The row of games under the strip shows only games the admin picked. In the **Game ribbon** section of **Landing page**, add a game from the list of the games that are live on this server and write its genre. Every language has its own row, pick the games for each one. The row stays hidden while it has no game.

## Heartbeat$new$),
    updated_at = now()
WHERE slug = 'admin-side';
