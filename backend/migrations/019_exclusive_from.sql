-- Only this connection can start later, so clients that are online have time to move first
ALTER TABLE game_modules ADD COLUMN exclusive_from TIMESTAMPTZ;
UPDATE game_modules SET exclusive_from = now() WHERE exclusive;
ALTER TABLE game_modules DROP COLUMN exclusive;
