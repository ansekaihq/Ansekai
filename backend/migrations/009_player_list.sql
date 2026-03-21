-- The panel shows the last sign in, and it lists the players of a game from the newest
ALTER TABLE players ADD COLUMN last_sign_in_at TIMESTAMPTZ;
UPDATE players SET last_sign_in_at = created_at;
CREATE INDEX players_game_created ON players (game_id, created_at DESC);
