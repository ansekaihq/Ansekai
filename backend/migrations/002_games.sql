-- Every account starts on the free plan
ALTER TABLE users ADD COLUMN plan TEXT NOT NULL DEFAULT 'solo' CHECK (plan IN ('solo', 'studio', 'live'));

-- Games of an account, the plan decides how many it can have
CREATE TABLE games (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    owner_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    genre TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE UNIQUE INDEX games_owner_name ON games (owner_id, lower(name));
