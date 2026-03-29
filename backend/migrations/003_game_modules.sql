-- The key that a game client sends, it only says which game is talking so it isn't a secret
ALTER TABLE games ADD COLUMN api_key TEXT NOT NULL UNIQUE DEFAULT replace(gen_random_uuid()::text, '-', '');

-- Settings of a module of a game, a missing row means the defaults
CREATE TABLE game_modules (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    module TEXT NOT NULL,
    protocol TEXT NOT NULL DEFAULT 'tcp' CHECK (protocol IN ('tcp', 'udp')),
    PRIMARY KEY (game_id, module)
);

-- Sign in methods of a game, a missing row means that the method is off
CREATE TABLE game_auth_methods (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    method TEXT NOT NULL,
    enabled BOOLEAN NOT NULL,
    PRIMARY KEY (game_id, method)
);

-- Players of a game, the same email can play many games with a different password
CREATE TABLE players (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    email TEXT NOT NULL,
    password_hash TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, email)
);

CREATE TABLE player_sessions (
    token_hash TEXT PRIMARY KEY,
    player_id UUID NOT NULL REFERENCES players (id) ON DELETE CASCADE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX player_sessions_player_id ON player_sessions (player_id);
CREATE INDEX player_sessions_expires_at ON player_sessions (expires_at);
