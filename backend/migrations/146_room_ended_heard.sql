-- The end of a room of another server is heard once: the member that ran it said it again and again and each time its use went on the bill of the game
ALTER TABLE rooms ADD COLUMN IF NOT EXISTS ended_heard BOOLEAN NOT NULL DEFAULT false;
