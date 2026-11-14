-- 040 got this column after some servers had run it, a server that ran the old 040 gets it here
ALTER TABLE room_players ADD COLUMN IF NOT EXISTS invited BOOLEAN NOT NULL DEFAULT true;
