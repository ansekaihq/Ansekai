-- Rooms run code with players for a while and keep nothing, a template says what code and how fast
CREATE TABLE room_templates (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    tick_rate INTEGER NOT NULL DEFAULT 8 CHECK (tick_rate IN (1, 2, 4, 8, 16, 32, 64, 128)),
    max_players INTEGER NOT NULL DEFAULT 16 CHECK (max_players BETWEEN 1 AND 1000),
    empty_close INTEGER CHECK (empty_close BETWEEN 1 AND 86400), -- Seconds without a player before the room ends, null never ends it for that
    lifetime INTEGER NOT NULL DEFAULT 3600 CHECK (lifetime BETWEEN 10 AND 86400),
    source TEXT NOT NULL DEFAULT '',
    live_version INTEGER,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, name)
);

CREATE TABLE room_template_versions (
    template_id UUID NOT NULL REFERENCES room_templates (id) ON DELETE CASCADE,
    version INTEGER NOT NULL,
    source TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (template_id, version)
);

-- Every room that was opened, the open ones live in the memory of the server that runs them
CREATE TABLE rooms (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    template_id UUID REFERENCES room_templates (id) ON DELETE SET NULL,
    template_name TEXT NOT NULL,
    version INTEGER NOT NULL,
    node TEXT NOT NULL,
    region TEXT NOT NULL,
    tick_rate INTEGER NOT NULL,
    open BOOLEAN NOT NULL DEFAULT true,
    players INTEGER NOT NULL DEFAULT 0,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    closes_at TIMESTAMPTZ NOT NULL,
    closed_at TIMESTAMPTZ,
    close_reason TEXT,
    result JSONB
);

CREATE INDEX rooms_open ON rooms (game_id) WHERE open;
CREATE INDEX rooms_game ON rooms (game_id, created_at DESC);

-- The players a room was opened for or that code sent to it, a player finds its room here
CREATE TABLE room_players (
    room_id UUID NOT NULL REFERENCES rooms (id) ON DELETE CASCADE,
    player_id UUID NOT NULL REFERENCES players (id) ON DELETE CASCADE,
    added_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (room_id, player_id)
);

CREATE INDEX room_players_player ON room_players (player_id, added_at DESC);
