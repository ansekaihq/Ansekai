-- Every module can ask for WebTransport, the connections page says how browsers reach it
UPDATE docs SET body = replace(body, $old$| WebSocket | A live connection that works in browsers too |$old$, $new$| WebSocket | A live connection that works in browsers too |
| WebTransport | UDP in browsers, a call that waits never holds back another connection. The WebSocket takes over where UDP is blocked |$new$),
    updated_at = now()
WHERE slug = 'connections';

UPDATE docs SET body = replace(body, $old$A browser can't open TCP or UDP, it stays on HTTP or moves to WebSocket. A failed move never breaks a call, the client keeps the connection it has.$old$, $new$A browser can't open TCP or UDP, it stays on HTTP or moves to WebSocket. A module that wants WebTransport moves a browser there. When UDP is blocked the SDK takes the WebSocket for it and doesn't try WebTransport again until the page is opened again. A failed move never breaks a call, the client keeps the connection it has.

WebTransport carries the same calls and changes as the WebSocket, on a stream of its own, over HTTP/3 on the UDP port of `ANTEIKU_WEBTRANSPORT_PORT`. Browsers only speak it over HTTP/3, there is no WebTransport over HTTP/2 in any of them, so the WebSocket is the way over TCP. Node has no WebTransport, it takes TCP or UDP.$new$),
    updated_at = now()
WHERE slug = 'connections';

UPDATE docs SET body = replace(body, $old$HTTP and WebSocket are protected by TLS.$old$, $new$HTTP and WebSocket are protected by TLS, WebTransport by the TLS of QUIC.$new$),
    updated_at = now()
WHERE slug = 'connections';
