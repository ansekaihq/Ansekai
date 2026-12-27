-- The mail accounts of a game: its developer connects them, and mails to its players go out through them and never through the mail server of the site.
-- One account is one sender address. The password is locked with the key of this server together with the server it is for, see game_mail/accounts.cpp
CREATE TABLE IF NOT EXISTS game_mail_accounts (
    id UUID PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    address TEXT NOT NULL CHECK (address = lower(address)),
    sender_name TEXT NOT NULL DEFAULT '',
    host TEXT NOT NULL,
    port INT NOT NULL CHECK (port IN (465, 587, 2525)),
    username TEXT NOT NULL,
    password TEXT NOT NULL,
    per_day INT NOT NULL CHECK (per_day BETWEEN 1 AND 10000000), -- What the provider takes in a day, the owner tells it
    is_main BOOLEAN NOT NULL DEFAULT false,                      -- The codes of players go out here, and every mail that names no address
    tested_at TIMESTAMPTZ,                                       -- One test came through since the server, the login or the address changed, players get nothing before
    rest_until TIMESTAMPTZ,                                      -- The server is away or refuses the login or the sender, it is tried again then
    rests INT NOT NULL DEFAULT 0,                                -- In a row, each is twice as long
    texts_refused INT NOT NULL DEFAULT 0,                        -- Mails in a row whose text it didn't take
    slow_until TIMESTAMPTZ DEFAULT 'infinity',                   -- It sends beside the other slow ones until then, a new account is one
    served_at TIMESTAMPTZ,                                       -- Its mails were taken last then, who waits longest is next
    last_stage TEXT,                                             -- Where the last refusal of the account came and what the server said, three digits
    last_code INT,
    last_error_at TIMESTAMPTZ,
    last_sent_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, address)
);

CREATE UNIQUE INDEX IF NOT EXISTS game_mail_accounts_main ON game_mail_accounts (game_id) WHERE is_main;

-- Mails to players, the ones that wait and what became of the others. The player has no foreign key: a mail is written inside of the transaction of server
-- code that may hold the row of the player later, and a delete of the player would wait for it the other way round. A mail whose player is gone isn't sent
CREATE TABLE IF NOT EXISTS game_mails (
    id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    game_id UUID NOT NULL,
    account_id UUID NOT NULL REFERENCES game_mail_accounts (id) ON DELETE CASCADE,
    player_id UUID,                              -- Empty for a test, that one goes to the owner
    type TEXT NOT NULL CHECK (type IN ('reset', 'verify', 'change', 'move', 'custom', 'test')),
    priority INT NOT NULL,                       -- Codes 0, mails of code 1
    proven BOOLEAN NOT NULL DEFAULT false,       -- The address was proven when the mail was written, such mails have the last part of the day for themselves
    to_address TEXT,                             -- Only of a test, every other mail reads the address when it goes out
    ticket_hash TEXT,                            -- Of a code: reset, verify, change to the new address and move to the one the player has
    locale TEXT NOT NULL DEFAULT 'en',
    dedupe_key TEXT,
    token TEXT NOT NULL,                         -- In the Message-ID, the same in every try: a mail app shows one mail then
    state TEXT NOT NULL DEFAULT 'waiting' CHECK (state IN ('waiting', 'sent', 'unsure', 'failed')),
    attempts INT NOT NULL DEFAULT 0,             -- Counted when a mail is taken and not when it ended: one that ends the server runs out of tries too
    next_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL,             -- Nobody wants it after this
    stage TEXT,                                  -- Where it was refused, and the three digits
    code INT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    done_at TIMESTAMPTZ
);

CREATE INDEX IF NOT EXISTS game_mails_waiting ON game_mails (account_id, priority, id) WHERE state = 'waiting';
CREATE INDEX IF NOT EXISTS game_mails_done ON game_mails (account_id, done_at) WHERE done_at IS NOT NULL;
CREATE INDEX IF NOT EXISTS game_mails_player ON game_mails (player_id, created_at) WHERE player_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS game_mails_game ON game_mails (game_id, id);
CREATE INDEX IF NOT EXISTS game_mails_created ON game_mails (created_at);
CREATE UNIQUE INDEX IF NOT EXISTS game_mails_key ON game_mails (player_id, dedupe_key) WHERE dedupe_key IS NOT NULL AND state <> 'failed';
