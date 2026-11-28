-- While a player is in a room on another server, that server holds the data of the player and the home sends its own changes there first
-- The rows outlive a restart of the home, so it never writes over what a room still holds
CREATE TABLE data_leases (
    game_id TEXT NOT NULL,
    player_id TEXT NOT NULL,
    node TEXT NOT NULL,
    token TEXT NOT NULL UNIQUE,
    expires_at TIMESTAMPTZ NOT NULL,
    PRIMARY KEY (game_id, player_id)
);
