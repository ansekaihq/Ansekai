-- The admin side opens for one session at a time: with the password, the code of the app and a code by mail. Every critical action asks for all three again

-- Until when this session may use the admin side
ALTER TABLE sessions ADD COLUMN admin_until TIMESTAMPTZ;

-- When a sign in with the password and the second step made this session, for a few minutes after that only the code by mail is missing
ALTER TABLE sessions ADD COLUMN admin_ready_at TIMESTAMPTZ;

-- A sign in with Google and a new password over the inbox wait for the second step like any other, but nobody typed the password there
ALTER TABLE second_factor_tickets ADD COLUMN with_password BOOLEAN NOT NULL DEFAULT false;

-- Wrong passwords and codes an admin typed on the admin side. They count apart from those of the sign in, so they never close it
ALTER TABLE users ADD COLUMN admin_fails INT NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN admin_fails_since TIMESTAMPTZ;

-- What waits for the code of a mail: opening the admin side, or one critical action
CREATE TABLE admin_confirms (
    ticket_hash TEXT PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    session_hash TEXT NOT NULL,        -- Only the session that asked can use it
    access_epoch INT NOT NULL,         -- Of the account when it was asked for, a new password or email since ends it
    kind TEXT NOT NULL CHECK (kind IN ('unlock', 'action')),
    digest TEXT NOT NULL,              -- Of the whole request, the code opens this one and no other
    words JSONB NOT NULL,              -- What the mail says it does, line by line
    code_hash TEXT NOT NULL,           -- Over the ticket, the digest and the code
    attempts INT NOT NULL DEFAULT 0,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    used_at TIMESTAMPTZ,               -- It stays until it runs out, its mail counts as long
    expires_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX admin_confirms_user ON admin_confirms (user_id, created_at);
