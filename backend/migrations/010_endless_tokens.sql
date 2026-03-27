-- Zero days means tokens that never end, their sessions have no end time
ALTER TABLE game_tokens DROP CONSTRAINT game_tokens_days_check;
ALTER TABLE game_tokens ADD CONSTRAINT game_tokens_days_check CHECK (days BETWEEN 0 AND 3650);
ALTER TABLE player_sessions ALTER COLUMN expires_at DROP NOT NULL;
