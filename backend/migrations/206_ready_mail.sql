-- Addresses of ours for the mails of games: name@ansekai.games, sent over Amazon SES by the main. The address stands beside the own accounts of a game on its
-- home, everything about names, limits and what became of a mail is on the main. See game_mail/ARCHITECTURE.md

-- One of kind ready has no server and no login. Its password stays empty: a version that doesn't know the kind sends nothing with it then
ALTER TABLE game_mail_accounts ADD COLUMN kind TEXT NOT NULL DEFAULT 'own' CHECK (kind IN ('own', 'ready'));
ALTER TABLE game_mail_accounts ADD COLUMN reply_to TEXT NOT NULL DEFAULT ''; -- Where answers go, a ready address has no inbox

CREATE UNIQUE INDEX game_mail_accounts_ready ON game_mail_accounts (game_id) WHERE kind = 'ready';

-- What the account of a developer may send in a day over all its games: the number of its plan, or one the admin approved. The nodes hear it with the account
ALTER TABLE users ADD COLUMN mail_day_limit INT CHECK (mail_day_limit > 0);
ALTER TABLE users ADD COLUMN mail_day_plan TEXT;              -- The plan it was approved on, the number ends with a smaller one
ALTER TABLE users ADD COLUMN mail_stopped TEXT CHECK (mail_stopped IN ('texts', 'all')); -- Texts are mails of code, all is codes and tests too
ALTER TABLE users ADD COLUMN mail_stopped_why TEXT;           -- bounces, complaints, admin or amazon
ALTER TABLE users ADD COLUMN mail_stopped_at TIMESTAMPTZ;
ALTER TABLE users ADD COLUMN mail_lifted_at TIMESTAMPTZ;      -- What came before it doesn't count any more
ALTER TABLE users ADD COLUMN mail_tenant_at TIMESTAMPTZ;      -- Amazon knows the developer since then, each one stands for its own mails there

-- The name before the @. The game that sent a mail under it keeps it for life: whoever said no to an address said it to this one
CREATE TABLE ready_names (
    name TEXT PRIMARY KEY,
    game_id UUID,                -- Without a foreign key, the name of a deleted game rests a while
    owner_id UUID,
    used BOOLEAN NOT NULL DEFAULT false,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    released_at TIMESTAMPTZ,
    closed BOOLEAN NOT NULL DEFAULT false -- The admin took it away, nobody gets it again
);

CREATE UNIQUE INDEX ready_names_game ON ready_names (game_id) WHERE released_at IS NULL AND NOT closed;

-- Every mail the main handed to Amazon, for a month. No address stands here, only what the same address gives again
CREATE TABLE ready_mails (
    id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY, -- Goes along as a tag, what becomes of the mail later comes back with it
    owner_id UUID,               -- Empty for a check of the admin
    game_id UUID,
    token TEXT NOT NULL,         -- The same in every try of a mail
    kind TEXT NOT NULL CHECK (kind IN ('text', 'code', 'test', 'check')),
    proven BOOLEAN NOT NULL DEFAULT false,
    to_key TEXT NOT NULL,
    tagged BOOLEAN NOT NULL DEFAULT false, -- With something behind a plus, the mailbox behind it may be fine when this one isn't there
    state TEXT NOT NULL CHECK (state IN ('sending', 'sent', 'later', 'unsure', 'refused')),
    why TEXT NOT NULL DEFAULT '',
    tries INT NOT NULL DEFAULT 1,
    message_id TEXT NOT NULL DEFAULT '',
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    sending_at TIMESTAMPTZ,      -- Of the last try, the limits count from here. Empty when Amazon surely didn't take it
    bounced_at TIMESTAMPTZ,
    complained_at TIMESTAMPTZ,
    UNIQUE (game_id, token)
);

CREATE INDEX ready_mails_day ON ready_mails (owner_id, sending_at) INCLUDE (kind, proven, to_key, game_id) WHERE state IN ('sending', 'sent', 'unsure');
CREATE INDEX ready_mails_to ON ready_mails (to_key, sending_at) WHERE kind = 'code' AND NOT proven;
CREATE INDEX ready_mails_sent ON ready_mails (sending_at);
CREATE INDEX ready_mails_created ON ready_mails (created_at);

-- Mailboxes that get nothing: for everybody when it isn't there, for one developer when it sent a mail back or its owner called one spam, and no invitations for one
-- that wants none
CREATE TABLE ready_blocked (
    to_key TEXT NOT NULL,
    owner_id UUID REFERENCES users (id) ON DELETE CASCADE,
    reason TEXT NOT NULL CHECK (reason IN ('bounced', 'returned', 'complained', 'invites')),
    until TIMESTAMPTZ,           -- Empty has no end
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE NULLS NOT DISTINCT (to_key, owner_id, reason)
);

-- Whom a developer sends tests to, they agreed to it themselves
CREATE TABLE mail_testers (
    owner_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    address TEXT NOT NULL CHECK (address = lower(address)),
    invited_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    confirmed_at TIMESTAMPTZ,
    removed_at TIMESTAMPTZ,      -- Kept for a while, the invitations of a day are counted from here
    PRIMARY KEY (owner_id, address)
);

CREATE INDEX mail_testers_address ON mail_testers (address, invited_at);

-- Whoever needs more mails a day asks for it, the last question of an account is the one that counts
CREATE TABLE mail_limit_requests (
    user_id UUID PRIMARY KEY REFERENCES users (id) ON DELETE CASCADE,
    wanted INT NOT NULL CHECK (wanted > 0),
    purpose TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'approved', 'rejected')),
    granted INT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    decided_at TIMESTAMPTZ
);

CREATE INDEX mail_limit_requests_status ON mail_limit_requests (status, created_at);

ALTER TABLE site_settings ADD COLUMN ready_mail BOOLEAN NOT NULL DEFAULT false;
ALTER TABLE site_settings ADD COLUMN ready_mail_checked_at TIMESTAMPTZ;     -- A bounce and a complaint found their way back then
ALTER TABLE site_settings ADD COLUMN ready_mail_checked_for TEXT NOT NULL DEFAULT ''; -- With these settings, other ones need a new check
ALTER TABLE site_settings ADD COLUMN ready_mail_strangers_at TIMESTAMPTZ;   -- Amazon knows the sender of the codes to unproven addresses
ALTER TABLE site_settings ADD COLUMN ready_mail_counts_from TIMESTAMPTZ;    -- The admin looked at the bounces before it

-- What they cost, like the other things that are paid by use
CREATE TABLE mail_usage (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    mails BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, month)
);

ALTER TABLE usage_days ADD COLUMN mails BIGINT NOT NULL DEFAULT 0;

-- Who carried the proof of an address. The mail account of a developer is a server of the developer, who can read there what a player should have read. So what goes
-- out below our domain with words of a developer asks for a proof that came with a mail of ours, or from Google: nobody has one yet, the next sign in with Google brings it
ALTER TABLE players ADD COLUMN email_sure_at TIMESTAMPTZ;
ALTER TABLE player_codes ADD COLUMN ours BOOLEAN NOT NULL DEFAULT false;
