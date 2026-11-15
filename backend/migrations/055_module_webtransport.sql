-- A module can ask for WebTransport, browsers take it and the rest stays on what they reach
ALTER TABLE game_modules DROP CONSTRAINT IF EXISTS game_modules_mode_check;
ALTER TABLE game_modules ADD CONSTRAINT game_modules_mode_check CHECK (mode IN ('http', 'websocket', 'webtransport', 'tcp', 'udp'));
