-- Numbers of this server every minute, and of each game with something happening, kept a while for the graphs of the panel
-- Every server keeps its own, the main asks them; values are JSON so a new number needs no new column
CREATE TABLE metric_server (
    resolution INT NOT NULL, -- Seconds: a minute, or an hour that sums its minutes
    at TIMESTAMPTZ NOT NULL,
    values JSONB NOT NULL,
    PRIMARY KEY (resolution, at)
);

CREATE TABLE metric_games (
    game_id UUID NOT NULL,
    resolution INT NOT NULL,
    at TIMESTAMPTZ NOT NULL,
    values JSONB NOT NULL,
    PRIMARY KEY (game_id, resolution, at)
);

CREATE INDEX metric_games_at ON metric_games (resolution, at);
