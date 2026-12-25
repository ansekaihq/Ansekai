-- A home writes for the rooms of its games on other servers, and the answer may get lost: when the home starts again before it goes out, or when its connection
-- to the database breaks at the end of a transaction. The same writes come again then, the number of the last one that is done is saved with them.
-- In a table of its own that only the trips of one server for one game touch: a row that others change too would make both wait for each other
CREATE TABLE IF NOT EXISTS room_writes (
    game_id UUID NOT NULL,
    node TEXT NOT NULL,     -- The server of the rooms
    name TEXT NOT NULL,     -- What it calls its side of the game, a new name when it started again: its numbers begin at one then
    number BIGINT NOT NULL,
    at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, node, name)
);

-- What a room on another server used in all when its home counted it last, and the beat that said it: a beat that comes twice counts once.
-- A main that goes back to the build before this writes beat_at alone, so told_use only counts while told_at is the same moment
ALTER TABLE rooms ADD COLUMN IF NOT EXISTS told_use JSONB;
ALTER TABLE rooms ADD COLUMN IF NOT EXISTS told_at TIMESTAMPTZ;
