-- How the players of a room reach it, like the settings of a module
ALTER TABLE room_templates
    ADD COLUMN mode TEXT NOT NULL DEFAULT 'websocket' CHECK (mode IN ('websocket', 'tcp', 'udp')),
    ADD COLUMN delivery TEXT NOT NULL DEFAULT 'reliable' CHECK (delivery IN ('reliable', 'reliable_unordered', 'sequenced', 'unreliable')),
    ADD COLUMN encryption TEXT NOT NULL DEFAULT 'chacha20_poly1305',
    ADD COLUMN key_exchange TEXT NOT NULL DEFAULT 'tls';
