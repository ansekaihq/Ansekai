-- The reports of cheats of rooms on a server without ScyllaDB, like the lines of their logs: the panel lists them with the player and how suspicious
CREATE TABLE cheat_logs (
    id BIGSERIAL PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    template_name TEXT NOT NULL,
    failed BOOLEAN NOT NULL DEFAULT false,
    message TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX cheat_logs_game ON cheat_logs (game_id, id DESC);
