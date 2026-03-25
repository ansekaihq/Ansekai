-- How the client of a module connects and how its messages are sealed
ALTER TABLE game_modules ADD COLUMN mode TEXT NOT NULL DEFAULT 'http' CHECK (mode IN ('http', 'tcp', 'udp'));
ALTER TABLE game_modules ADD COLUMN encryption TEXT NOT NULL DEFAULT 'chacha20_poly1305'
    CHECK (encryption IN ('chacha20_poly1305', 'aes_256_gcm'));
