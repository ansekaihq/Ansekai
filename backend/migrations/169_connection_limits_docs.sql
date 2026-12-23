-- Connections of one address, and sockets that say nothing
UPDATE docs SET body = replace(body, $old$| `ANSEKAI_INSECURE_LINK` | `false` | Hands out keys without TLS, only on your own machine |$old$,
  $new$| `ANSEKAI_INSECURE_LINK` | `false` | Hands out keys without TLS, only on your own machine |
| `ANSEKAI_ADDRESS_LIMIT` | `256` | Connections one address has at once on each of these ports, an IPv6 line counts as one |
| `ANSEKAI_SOCKET_QUIET` | `90` | Seconds after which a WebSocket that answers no ping is closed, it is asked after a third of them |$new$), updated_at = now()
WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$## Only this connection$old$, $new$## How long a connection lives

The server asks a WebSocket that says nothing whether it is still there, browsers and the SDKs answer by themselves. One that doesn't answer for 90 seconds is closed, so a phone that lost its network leaves its room. A client that reads none of what waits for it for 2 minutes, or an upload that sends nothing for a minute, is closed too. One address has 256 connections at once on each port, players behind one router share them.

## Only this connection$new$), updated_at = now()
WHERE slug = 'connections';
