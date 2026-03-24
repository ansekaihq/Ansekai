-- Values that a whole game shares, one row for each path so a change touches only that path
CREATE TABLE realtime_nodes (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    path TEXT COLLATE "C" NOT NULL,
    value JSONB NOT NULL,
    version BIGINT NOT NULL,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, path)
);

-- The row of a game is also the lock that puts its writes in one order
CREATE TABLE realtime_games (
    game_id UUID PRIMARY KEY REFERENCES games (id) ON DELETE CASCADE,
    revision BIGINT NOT NULL DEFAULT 0,
    nodes INTEGER NOT NULL DEFAULT 0
);

-- The last changes, a client that comes back only asks for what it missed
CREATE TABLE realtime_changes (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    revision BIGINT NOT NULL,
    path TEXT NOT NULL,
    value JSONB, -- Empty means that the path was deleted
    PRIMARY KEY (game_id, revision)
);

-- A browser can only keep a connection open with this one
ALTER TABLE game_modules DROP CONSTRAINT game_modules_mode_check;
ALTER TABLE game_modules ADD CONSTRAINT game_modules_mode_check CHECK (mode IN ('http', 'websocket', 'tcp', 'udp'));
