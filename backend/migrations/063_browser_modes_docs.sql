-- The connections page says what a browser takes for a module on TCP or UDP
UPDATE docs SET body = replace(body, $old$A browser can't open TCP or UDP, it stays on HTTP or moves to WebSocket. A module that wants WebTransport moves a browser there.$old$, $new$A browser can't open TCP or UDP. A module on TCP or UDP names what browsers take instead in its settings: WebTransport, WebSocket or both, both by default. With both a browser tries WebTransport first and takes the WebSocket where UDP is blocked. Only this connection lets those in too, so browsers keep working when a module only takes TCP or UDP. A module that wants WebTransport moves a browser there.$new$),
    updated_at = now()
WHERE slug = 'connections';
