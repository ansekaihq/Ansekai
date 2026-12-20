-- A player whose moves broke the rules this much is kicked from the rooms of a template, nobody is kicked without it
ALTER TABLE room_templates ADD COLUMN kick_suspicion REAL CHECK (kick_suspicion IS NULL OR (kick_suspicion > 0 AND kick_suspicion < 1));
