-- A second step for the sign in of an admin: a code of an authenticator app, or a recovery code when the phone is gone
ALTER TABLE users ADD COLUMN totp_secret TEXT;          -- Base32, set once the first code from the app was right
ALTER TABLE users ADD COLUMN totp_pending TEXT;         -- A secret shown to the admin that waits for its first code
ALTER TABLE users ADD COLUMN totp_last_step BIGINT NOT NULL DEFAULT 0; -- A code works once, a seen one is refused
ALTER TABLE users ADD COLUMN second_factor_fails INT NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN second_factor_fails_since TIMESTAMPTZ;

CREATE TABLE recovery_codes (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    code_hash TEXT NOT NULL,
    used_at TIMESTAMPTZ,
    PRIMARY KEY (user_id, code_hash)
);

-- The password was right, the browser holds this ticket until the second step
CREATE TABLE second_factor_tickets (
    ticket_hash TEXT PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    attempts INT NOT NULL DEFAULT 0,
    expires_at TIMESTAMPTZ NOT NULL
);
