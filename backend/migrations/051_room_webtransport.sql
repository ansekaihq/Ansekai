-- A template can ask for WebTransport, browsers reach its rooms over HTTP/3 and the rest takes the WebSocket
ALTER TABLE room_templates DROP CONSTRAINT IF EXISTS room_templates_mode_check;
ALTER TABLE room_templates ADD CONSTRAINT room_templates_mode_check CHECK (mode IN ('websocket', 'webtransport', 'tcp', 'udp'));
