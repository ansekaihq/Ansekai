-- OAuth 2.1: other programs act for an account with what its owner allowed, the MCP server of AI assistants is the first of them
-- Only hashes of codes, tokens and secrets are here, the program is the only one that ever sees them

-- A program that asks for access, most register themselves (RFC 7591) and have no secret, they prove themselves with PKCE
CREATE TABLE oauth_clients (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    uri TEXT, -- Its homepage, the consent page links it
    redirect_uris TEXT[] NOT NULL CHECK (cardinality(redirect_uris) BETWEEN 1 AND 10),
    secret_hash TEXT, -- Only a confidential client has one
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    last_used_at TIMESTAMPTZ
);

-- An authorization that waits on the consent page, it lasts a few minutes
CREATE TABLE oauth_requests (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    client_id TEXT NOT NULL REFERENCES oauth_clients (id) ON DELETE CASCADE,
    redirect_uri TEXT NOT NULL,
    state TEXT NOT NULL,
    challenge TEXT NOT NULL, -- PKCE, the S256 of the verifier
    scopes TEXT[] NOT NULL,
    resource TEXT NOT NULL,
    expires_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX oauth_requests_expiry ON oauth_requests (expires_at);

-- What an account allowed a program: its scopes and its games, no games means every game of the account
-- Tokens follow it, taking it back ends them all
CREATE TABLE oauth_grants (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    client_id TEXT NOT NULL REFERENCES oauth_clients (id) ON DELETE CASCADE,
    scopes TEXT[] NOT NULL CHECK (cardinality(scopes) > 0),
    games UUID[],
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    last_used_at TIMESTAMPTZ,
    UNIQUE (user_id, client_id)
);

-- A code is used once within a minute, a second use ends the tokens the first one gave
CREATE TABLE oauth_codes (
    code_hash TEXT PRIMARY KEY,
    grant_id UUID NOT NULL REFERENCES oauth_grants (id) ON DELETE CASCADE,
    redirect_uri TEXT NOT NULL,
    challenge TEXT NOT NULL,
    resource TEXT NOT NULL,
    family UUID NOT NULL DEFAULT gen_random_uuid(), -- The tokens that come from it
    expires_at TIMESTAMPTZ NOT NULL,
    used_at TIMESTAMPTZ
);

CREATE INDEX oauth_codes_expiry ON oauth_codes (expires_at);

-- An access token for an hour and a refresh token for a month, every refresh gives a new pair
-- A refresh token used twice was stolen or copied, its whole family ends
CREATE TABLE oauth_tokens (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    grant_id UUID NOT NULL REFERENCES oauth_grants (id) ON DELETE CASCADE,
    family UUID NOT NULL,
    access_hash TEXT NOT NULL UNIQUE,
    refresh_hash TEXT NOT NULL UNIQUE,
    resource TEXT NOT NULL,
    access_expires_at TIMESTAMPTZ NOT NULL,
    refresh_expires_at TIMESTAMPTZ NOT NULL,
    rotated_at TIMESTAMPTZ, -- Its refresh token was used, a newer pair replaced it
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX oauth_tokens_family ON oauth_tokens (family);
CREATE INDEX oauth_tokens_grant ON oauth_tokens (grant_id);
CREATE INDEX oauth_tokens_expiry ON oauth_tokens (refresh_expires_at);
