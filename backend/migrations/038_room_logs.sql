-- What the code of rooms printed, for a server without ScyllaDB
CREATE TABLE room_logs (
    id BIGSERIAL PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    template_name TEXT NOT NULL,
    failed BOOLEAN NOT NULL DEFAULT false,
    message TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX room_logs_game ON room_logs (game_id, id DESC);
