-- A module can stay away from game clients, only server side code reaches it then
ALTER TABLE game_modules ADD COLUMN sdk_access BOOLEAN NOT NULL DEFAULT true;
