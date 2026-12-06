-- A game over the game limit of the plan of its account is locked: players are cut, its loops stop and its settings can't be changed,
-- the owner still opens it. It is let go when the account has a plan with room for it again
ALTER TABLE games ADD COLUMN locked_at TIMESTAMPTZ;
