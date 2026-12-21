-- A room sends each player only the synced objects this many meters from one of its own, null sends every object to everyone
ALTER TABLE room_templates ADD COLUMN interest_radius REAL CHECK (interest_radius IS NULL OR (interest_radius >= 1 AND interest_radius <= 10000));
