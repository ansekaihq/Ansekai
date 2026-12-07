-- When a player was last seen, a session that never ends doesn't sign in again, so the last sign in can't tell
ALTER TABLE players ADD COLUMN last_seen_at TIMESTAMPTZ;
UPDATE players SET last_seen_at = COALESCE(last_sign_in_at, created_at);

-- Guests not seen for this many days go with their data, 0 keeps them for good
-- The days count from guests_from too: it moves while the game is stopped, so a lock never makes guests look gone
ALTER TABLE game_tokens ADD COLUMN guest_days INT NOT NULL DEFAULT 0;
ALTER TABLE game_tokens ADD COLUMN guests_from TIMESTAMPTZ NOT NULL DEFAULT '-infinity';

CREATE INDEX players_idle_guests ON players (game_id, last_seen_at) WHERE email IS NULL;
