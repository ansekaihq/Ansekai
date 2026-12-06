-- The game the owner picked to stay open when the plan has room for fewer games: picked ones go first, the rest by age
ALTER TABLE games ADD COLUMN preferred_at TIMESTAMPTZ;
