-- Rooms can take WebTransport, the rooms page, the page of the Web SDK and the configuration say how
UPDATE docs SET body = replace(body, $old$| Connection | WebSocket, TCP or UDP, with delivery, encryption and key exchange like the settings of a module |$old$, $new$| Connection | WebSocket, WebTransport, TCP or UDP, with delivery, encryption and key exchange like the settings of a module |$new$),
    updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$Players of JSON and of the binary format can be in the same room.$old$, $new$Players of JSON and of the binary format can be in the same room.

## WebTransport

WebTransport is UDP for browsers: HTTP/3 over QUIC with the certificate of the HTTPS port. A template with WebTransport lets a browser talk to its room like a game in Node does with UDP. What must arrive, like the replies and the messages of the code, goes on a stream. The state and the pings go as datagrams: a lost one is never sent again as it was, the next change carries everything the player is missing, so a late packet never holds back a newer one. `room.input` goes as a datagram too and may get lost, an input of every frame is sent again with the next frame anyway.

Where UDP is blocked, the SDK joins with the WebSocket after a few seconds. Node has no WebTransport and takes the WebSocket too.$new$),
    updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$The template picks the connection like the settings of a module: WebSocket, TCP or UDP with its delivery, encryption and key exchange. Node takes TCP or UDP when the template asks for it, a browser always joins with a WebSocket. `room.protocol` tells which one a room uses.$old$, $new$The template picks the connection like the settings of a module: WebSocket, WebTransport, TCP or UDP with its delivery, encryption and key exchange. Node takes TCP or UDP when the template asks for it. A browser takes WebTransport when the template asks for it and the WebSocket otherwise, or when UDP is blocked. `room.protocol` tells which one a room uses.$new$),
    updated_at = now()
WHERE slug = 'web-sdk';

UPDATE docs SET body = replace(body, $old$| `ANTEIKU_TLS_PORT` | `4443` | HTTPS for game clients, it hands out the keys of TCP and UDP |$old$, $new$| `ANTEIKU_TLS_PORT` | `4443` | HTTPS for game clients, it hands out the keys of TCP and UDP |
| `ANTEIKU_WEBTRANSPORT_PORT` | the TLS port | UDP for rooms in browsers with the same certificate, `0` keeps it closed. A certificate the server made itself works in browsers when it is ECDSA and lives 14 days at most, the SDK pins it by its hash |$new$),
    updated_at = now()
WHERE slug = 'configuration';
