-- A player can sign in with Google, the subject of its Google account stays the same when the email changes
ALTER TABLE players ADD COLUMN google_id TEXT;
ALTER TABLE players ADD CONSTRAINT players_google UNIQUE (game_id, google_id);

-- A Google player has the email of its account and no password, a guest still has neither
ALTER TABLE players DROP CONSTRAINT players_guest_or_account;
ALTER TABLE players ADD CONSTRAINT players_guest_or_account CHECK ((email IS NULL) = (password_hash IS NULL AND google_id IS NULL));

-- The OAuth clients of the game, a token Google made for another client is refused
ALTER TABLE game_auth_methods ADD COLUMN client_ids TEXT[] NOT NULL DEFAULT '{}';
