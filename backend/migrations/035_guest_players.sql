-- A guest plays without an email and a password, it can add them later and keep everything
ALTER TABLE players ALTER COLUMN email DROP NOT NULL;
ALTER TABLE players ALTER COLUMN password_hash DROP NOT NULL;
ALTER TABLE players ADD CONSTRAINT players_guest_or_account CHECK ((email IS NULL) = (password_hash IS NULL));
