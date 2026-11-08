-- A module can refuse every connection but its own
ALTER TABLE game_modules ADD COLUMN exclusive BOOLEAN NOT NULL DEFAULT false;

-- The SDKs that a game ships with, a game with the Web SDK always keeps HTTP open
ALTER TABLE games ADD COLUMN sdks TEXT[] NOT NULL DEFAULT '{web}';
