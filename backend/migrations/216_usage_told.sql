-- What accounts use on the servers of a network that has no ScyllaDB. Every server signs its rows with its member key and gives them to the main, which gives
-- each server the rows of the others for the accounts that have a game there. The kind is 'saves' or a month like 2026-12. The row a server writes about
-- itself, 'told', stands under an account nobody has. A node keeps the rows the main gave it here, so one that starts while the main is away has them.
-- Moments are in milliseconds since 1970
CREATE TABLE usage_told (
    account UUID NOT NULL,
    kind TEXT NOT NULL,
    server TEXT NOT NULL,
    body TEXT NOT NULL,                       -- The numbers as they were signed
    signature TEXT NOT NULL,
    told_at BIGINT NOT NULL,                  -- By the clock of the server, an older row never takes the place of a newer one
    taken_at BIGINT NOT NULL,                 -- By the clock of the main
    most JSONB NOT NULL DEFAULT '{}',         -- The largest numbers of a month so far
    used_until BIGINT NOT NULL DEFAULT 0,     -- What it added so far fills the dollars an hour up to this moment
    rate INT NOT NULL DEFAULT 1,              -- How many times those the admin allowed
    thrown JSONB NOT NULL DEFAULT '{}',       -- The numbers the admin threw away last, until the server tells less and so takes them back
    good JSONB NOT NULL DEFAULT '{}',         -- The largest ones before those
    PRIMARY KEY (account, kind, server)
);

CREATE INDEX usage_told_taken ON usage_told (taken_at);
CREATE INDEX usage_told_server ON usage_told (server);

-- Rows that say more than they should, they wait for the admin
CREATE TABLE usage_apart (
    account UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    kind TEXT NOT NULL,
    server TEXT NOT NULL,
    body TEXT NOT NULL,
    signature TEXT NOT NULL,
    told_at BIGINT NOT NULL,
    dollars DOUBLE PRECISION NOT NULL DEFAULT 0, -- What a month adds
    since BIGINT NOT NULL,                       -- When the first one was put here
    heard BIGINT NOT NULL,                       -- Until when the server had told everything before that one, 0 when it never did
    decided TEXT CHECK (decided IN ('through', 'away')), -- Only of saves, a month that was decided leaves
    PRIMARY KEY (account, kind, server)
);

-- The last months of servers that left the network, nobody tells them again
CREATE TABLE usage_left (
    account UUID NOT NULL,
    kind TEXT NOT NULL,
    server TEXT NOT NULL,
    body TEXT NOT NULL,
    signature TEXT NOT NULL,
    told_at BIGINT NOT NULL,
    taken_at BIGINT NOT NULL,
    most JSONB NOT NULL DEFAULT '{}',
    PRIMARY KEY (account, kind, server)
);

-- Since when the use on a server counts, in a network that shares over its main: what it told until its first whole round stays free
ALTER TABLE billing_servers ADD COLUMN counts_from BIGINT;
