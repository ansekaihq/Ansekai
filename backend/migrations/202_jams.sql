-- Game jams this server helps. Who joins one gets a place for one more game until it is over, and the game in it has the limits of the jam.
-- The plan of the account stays as it is
CREATE TABLE jams (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    slug TEXT NOT NULL UNIQUE,         -- In the link the host sends around
    name TEXT NOT NULL,
    page TEXT NOT NULL DEFAULT '',     -- Its own page, empty for one without
    about TEXT NOT NULL DEFAULT '',    -- A sentence or two about it, on the site and on its page here
    shown BOOLEAN NOT NULL DEFAULT false, -- The landing names it
    scene TEXT NOT NULL DEFAULT '',    -- Which picture of the site stands behind it, empty takes the first one
    logo BYTEA,                        -- Of the jam itself, as the browser of the admin made it small
    logo_type TEXT,
    logo_at TIMESTAMPTZ,               -- In its address, so a new one is never the old one out of a cache
    itch_jam_id BIGINT,                -- On itch.io: its list of submitted games goes by this number, NULL for a jam elsewhere
    code TEXT NOT NULL,                -- The host gives it to everybody who joined the jam
    loops INT NOT NULL DEFAULT 0,      -- Of the game in a place. Each limit counts when it is above the one of the plan, 0 leaves it to the plan
    loop_ticks INT NOT NULL DEFAULT 0,
    room_ticks INT NOT NULL DEFAULT 0,
    rooms INT NOT NULL DEFAULT 0,
    seats INT NOT NULL,
    open BOOLEAN NOT NULL DEFAULT true, -- Closed lets nobody else in, who is in stays
    let_in INT NOT NULL DEFAULT 0,     -- Accounts this code made past the pre-registration, never more than there are places. A new code starts over
    ends_at TIMESTAMPTZ NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- The itch.io account of an account, proven by a sign in there. Nothing of that sign in is kept but who it is
CREATE TABLE itch_accounts (
    user_id UUID PRIMARY KEY REFERENCES users (id) ON DELETE CASCADE,
    itch_id BIGINT NOT NULL UNIQUE,
    username TEXT NOT NULL,
    url TEXT NOT NULL,
    linked_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE jam_members (
    jam_id UUID NOT NULL REFERENCES jams (id) ON DELETE CASCADE,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    itch_id BIGINT,                    -- As it was when the account joined, NULL in a jam elsewhere
    itch_username TEXT NOT NULL DEFAULT '',
    itch_url TEXT NOT NULL DEFAULT '',
    way TEXT NOT NULL CHECK (way IN ('game', 'code')),
    joined_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    removed_at TIMESTAMPTZ,            -- The admin took it out, it can't come back by itself
    told INT NOT NULL DEFAULT 0,       -- Of the mails before the end: 30, 7 or 1 days
    game_id UUID REFERENCES games (id) ON DELETE SET NULL, -- In the place of this account. While the jam runs it doesn't count against the plan
    PRIMARY KEY (jam_id, user_id),
    UNIQUE (jam_id, itch_id)           -- One itch.io account joins once, whichever account it is linked to
);

CREATE INDEX jam_members_user ON jam_members (user_id);

-- A game is in one place at most
CREATE UNIQUE INDEX jam_members_game ON jam_members (game_id) WHERE game_id IS NOT NULL;

-- What the jam of a game adds to the plan, with the second it ends. The main writes it, a node hears it with the account
ALTER TABLE games ADD COLUMN extra_limits JSONB NOT NULL DEFAULT '{}';

CREATE INDEX games_extra_limits ON games (id) WHERE extra_limits <> '{}';

-- The limits of its games changed and their loops, clients and other servers don't know it yet. A server that stopped in between goes on with it
ALTER TABLE users ADD COLUMN jams_unsettled BOOLEAN NOT NULL DEFAULT false;

CREATE INDEX users_jams_unsettled ON users (id) WHERE jams_unsettled;

-- The application the admin made on itch.io, empty turns the sign in there off
ALTER TABLE site_settings ADD COLUMN itch_client_id TEXT NOT NULL DEFAULT '';
