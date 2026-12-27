-- A player proves its address with a code, and gets back in with one when the password is forgotten. Only the owner of a mailbox ever proved an address so far
-- when Google said so: a registration checks how it looks and nothing more. Google is the authority for its own domain, for the others the next sign in tells
ALTER TABLE players ADD COLUMN IF NOT EXISTS email_verified_at TIMESTAMPTZ;

-- Goes up whenever the old ways into an account close: a new password, another address, a sign in with Google that takes it over. Whatever began before that,
-- a sign in on its way or a ticket for a code, has the old number and opens nothing any more
ALTER TABLE players ADD COLUMN IF NOT EXISTS access_epoch BIGINT NOT NULL DEFAULT 0;

UPDATE players SET email_verified_at = now() WHERE google_id IS NOT NULL AND email LIKE '%@gmail.com' AND email_verified_at IS NULL;

-- A ticket is what the game client holds, the code comes to the mailbox. The code isn't here, not even its hash: it is made from the ticket with a key that is
-- on the disk of this server alone, so the same mail sent twice says the same and a copy of the database opens nothing
CREATE TABLE IF NOT EXISTS player_codes (
    ticket_hash TEXT PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    player_id UUID REFERENCES players (id) ON DELETE CASCADE, -- Empty when nobody has the address, the ticket looks the same and opens nothing
    purpose TEXT NOT NULL CHECK (purpose IN ('reset', 'verify', 'change')),
    address TEXT NOT NULL,                                    -- Where the code goes, with another purpose the same letters are another code
    from_address TEXT,                                        -- A change of the address: the one the player has now
    both_codes BOOLEAN NOT NULL DEFAULT false,                -- And that one was proven, so it has to agree with a code of its own
    access_epoch BIGINT NOT NULL DEFAULT 0,
    mailed BOOLEAN NOT NULL,                                  -- A ticket without a mail of its own opens with the code of a newer one in the inbox
    tries INT NOT NULL DEFAULT 0,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX IF NOT EXISTS player_codes_player ON player_codes (player_id, purpose, created_at) WHERE player_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS player_codes_address ON player_codes (game_id, address, purpose, created_at);
CREATE INDEX IF NOT EXISTS player_codes_created ON player_codes (created_at);
