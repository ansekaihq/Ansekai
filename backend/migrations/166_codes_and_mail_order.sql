-- A code belongs to its email, not to the one ticket that asked for it: when an email got enough mails for a while, a new ticket takes the code of the newest one
-- mailed tells which rows sent a mail and hold a code
ALTER TABLE email_codes ADD COLUMN mailed BOOLEAN NOT NULL DEFAULT true;
DELETE FROM email_codes;

-- What waits for a person goes out first: codes of accounts, then codes of sign ups, then the rest. A code that ran out isn't sent any more
ALTER TABLE mail_outbox ADD COLUMN priority SMALLINT NOT NULL DEFAULT 2, ADD COLUMN expires_at TIMESTAMPTZ;
DROP INDEX mail_outbox_waiting;
CREATE INDEX mail_outbox_waiting ON mail_outbox (priority, id) WHERE sent_at IS NULL;

-- The ID tokens of Google players signed in with, until they run out: one that someone else copied doesn't sign in again
CREATE TABLE google_tokens_used (
    token_hash TEXT PRIMARY KEY,
    used_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX google_tokens_used_expiry ON google_tokens_used (expires_at);
