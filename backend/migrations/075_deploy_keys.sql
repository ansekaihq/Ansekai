-- Keys a team gives its tools, like the CLI that pushes the Luau of a repository: each one is for one game and does only what its scopes allow
-- Only the hash of a key is here, the panel shows the key once
CREATE TABLE deploy_keys (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    prefix TEXT NOT NULL, -- The start of the key, the panel tells keys apart by it
    key_hash TEXT NOT NULL UNIQUE,
    scopes TEXT[] NOT NULL CHECK (scopes <@ ARRAY['read', 'write', 'publish', 'delete']::TEXT[] AND cardinality(scopes) > 0),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    last_used_at TIMESTAMPTZ
);

CREATE INDEX deploy_keys_game ON deploy_keys (game_id);
