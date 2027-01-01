-- Which machine is the main of a network. The number of the office goes up when a main comes back out of a copy: a paper says which machine has it from then
-- on, signed with the root key of the owner, which is on no server. Whatever stands in this schema is about this one server and is never taken over from another
CREATE SCHEMA IF NOT EXISTS office;

-- The papers this server saw. The one with the highest number counts, of two with the same number the one that was made later. The main has the key of its own
CREATE TABLE office.papers (
    number BIGINT NOT NULL CHECK (number > 1), -- 1 is a network whose main never came back out of a copy, there is no paper for it
    made_at BIGINT NOT NULL,                   -- Seconds since 1970, by the computer of the owner
    key TEXT NOT NULL,                         -- What the main signs its orders with
    body TEXT NOT NULL,                        -- The paper as it was signed
    signature TEXT NOT NULL,
    private_key TEXT NOT NULL DEFAULT '',      -- Only of the paper of this very server, locked like the secrets of site_settings
    head JSONB,                                -- The last batch of the log of changes before it
    taken_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (number, made_at, key)
);

-- What this server knows of itself, one row
CREATE TABLE office.here (
    one BOOLEAN PRIMARY KEY DEFAULT true CHECK (one),
    number BIGINT NOT NULL DEFAULT 1,             -- Without a root key there are no papers, a main that came back counts all the same
    runs TEXT[] NOT NULL DEFAULT '{}',            -- Its last starts, the newest first: two machines with the same disk don't follow one another
    money BIGINT NOT NULL DEFAULT 0,              -- Goes up with every charge and every event of Paddle, a file beside the database has the same number
    charges_held BOOLEAN NOT NULL DEFAULT false,  -- Nothing is charged until it is known what was paid since the copy
    copy_at BIGINT,                               -- When the copy was made this database came out of, seconds since 1970
    came_back BIGINT,                             -- The same on a node, the main hears it
    restored TEXT NOT NULL DEFAULT ''             -- Which restore this database went through last, a second run of it does nothing
);

INSERT INTO office.here DEFAULT VALUES;

-- On the main: which members know its paper. They take only orders that are signed with the key in it, the others know the key of the tickets alone
CREATE TABLE office.told (
    name TEXT PRIMARY KEY,
    number BIGINT NOT NULL
);

-- What is looked up once a main came back out of a copy, or a node did, with what came of it. The network page shows it
CREATE TABLE office.parts (
    part TEXT NOT NULL CHECK (part IN ('start', 'events', 'charges', 'games', 'server', 'back')),
    server TEXT NOT NULL DEFAULT '',            -- Of the parts server and back, the member that is asked
    state TEXT NOT NULL DEFAULT 'waiting' CHECK (state IN ('waiting', 'done')),
    problem TEXT NOT NULL DEFAULT '',           -- Why it waits
    lines JSONB NOT NULL DEFAULT '[]',
    copy_at BIGINT,                             -- Of the part back, the copy that node came out of
    changed_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (part, server)
);

-- Accounts another server knows in another way than the copy does: held, with another plan or a lower limit. No server hears of them until the admin chose
CREATE TABLE office.apart (
    user_id UUID NOT NULL,
    server TEXT NOT NULL,
    theirs JSONB NOT NULL,
    PRIMARY KEY (user_id, server)
);
