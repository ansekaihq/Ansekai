-- Code that keeps running at a tick rate, it has nothing to do with the calls of plugins
CREATE TABLE loops (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    tick_rate INTEGER NOT NULL DEFAULT 1 CHECK (tick_rate BETWEEN 1 AND 60),
    running BOOLEAN NOT NULL DEFAULT false, -- What the owner wants, a server that starts comes back to this
    source TEXT NOT NULL DEFAULT '',
    live_version INTEGER,
    last_error TEXT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, name)
);

CREATE INDEX loops_running ON loops (game_id) WHERE running;

CREATE TABLE loop_versions (
    loop_id UUID NOT NULL REFERENCES loops (id) ON DELETE CASCADE,
    version INTEGER NOT NULL,
    source TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (loop_id, version)
);

CREATE TABLE loop_logs (
    id BIGSERIAL PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    loop_name TEXT NOT NULL,
    failed BOOLEAN NOT NULL DEFAULT false,
    message TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX loop_logs_game ON loop_logs (game_id, id DESC);

CREATE TABLE loop_usage (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    ticks BIGINT NOT NULL DEFAULT 0,
    errors BIGINT NOT NULL DEFAULT 0,
    micros BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, month)
);
