-- Rooms run in the regions a game picked, on any server of the network, docs/rooms.md
ALTER TABLE games ADD COLUMN room_regions TEXT[] NOT NULL DEFAULT '{}'; -- Empty keeps rooms in the region of the game

-- Matching puts waiting players together, a player may open a room only when the template allows it
ALTER TABLE room_templates
    ADD COLUMN match_size INTEGER NOT NULL DEFAULT 2 CHECK (match_size BETWEEN 1 AND 1000),
    ADD COLUMN match_wait INTEGER NOT NULL DEFAULT 10 CHECK (match_wait BETWEEN 0 AND 600),
    ADD COLUMN players_open BOOLEAN NOT NULL DEFAULT false;

-- The home keeps the record of a room that runs on another server, that server tells it how the room is
ALTER TABLE rooms
    ADD COLUMN beat_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    ADD COLUMN close_request TEXT; -- A close the server of the room didn't hear yet

-- A player who opened a room or was sent to one finds it, only invited players keep others out
ALTER TABLE room_players ADD COLUMN invited BOOLEAN NOT NULL DEFAULT true;
