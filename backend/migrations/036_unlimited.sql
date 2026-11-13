-- A server of its own owner gives everyone the unlimited plan, nobody pays and no limit of a plan stops a game
ALTER TABLE site_settings ADD COLUMN unlimited BOOLEAN NOT NULL DEFAULT false;
