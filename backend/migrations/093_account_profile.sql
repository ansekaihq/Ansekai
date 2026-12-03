-- A picture of the account, small enough to live in the row: the panel shrinks it to 256 pixels before it sends it
ALTER TABLE users ADD COLUMN avatar BYTEA;
ALTER TABLE users ADD COLUMN avatar_type TEXT;
ALTER TABLE users ADD COLUMN avatar_at TIMESTAMPTZ;
