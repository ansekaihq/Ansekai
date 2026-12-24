-- One number says whether something that opens an account is still of today: it goes up when the password or the email of the account changes, and a session,
-- a code or a ticket that comes from before that opens nothing. What waits right now has the same number as its account and goes on
ALTER TABLE users ADD COLUMN IF NOT EXISTS access_epoch INT NOT NULL DEFAULT 0;
ALTER TABLE email_codes ADD COLUMN IF NOT EXISTS access_epoch INT NOT NULL DEFAULT 0;
ALTER TABLE second_factor_tickets ADD COLUMN IF NOT EXISTS access_epoch INT NOT NULL DEFAULT 0;

-- The codes of an account end with its password
CREATE INDEX IF NOT EXISTS email_codes_user ON email_codes (user_id) WHERE user_id IS NOT NULL;

-- Newer refresh tokens name the line they are of, so the record of a used one can go early. The records of older ones stay until the token runs out
ALTER TABLE oauth_tokens ADD COLUMN IF NOT EXISTS names_family BOOLEAN NOT NULL DEFAULT false;
