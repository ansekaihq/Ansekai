-- Saved values of players, one row for each key so a small change never rewrites everything
CREATE TABLE player_data (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    player_id UUID NOT NULL REFERENCES players (id) ON DELETE CASCADE,
    key TEXT NOT NULL,
    value JSONB NOT NULL,
    version BIGINT NOT NULL DEFAULT 1,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, player_id, key)
);

CREATE INDEX player_data_player ON player_data (player_id);

-- Settings that only one module has
ALTER TABLE game_modules ADD COLUMN settings JSONB NOT NULL DEFAULT '{}';
