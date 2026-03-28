-- How the tokens of the players of a game look and how long they live
-- The keys stay here because the game needs them for every token, they never leave except the public key
CREATE TABLE game_tokens (
    game_id UUID PRIMARY KEY REFERENCES games (id) ON DELETE CASCADE,
    type TEXT NOT NULL DEFAULT 'opaque' CHECK (type IN ('opaque', 'jwt_hs256', 'jwt_eddsa', 'paseto_v4_public')),
    days INTEGER NOT NULL DEFAULT 30 CHECK (days BETWEEN 1 AND 3650),
    secret TEXT NOT NULL,
    private_key TEXT NOT NULL,
    public_key TEXT NOT NULL
);
