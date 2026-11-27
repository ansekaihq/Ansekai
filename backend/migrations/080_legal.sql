-- Who sells through this site, the legal pages name it: a name, an address, an email and a country
ALTER TABLE site_settings ADD COLUMN legal JSONB NOT NULL DEFAULT '{}';

-- Every time someone accepted the terms: at the sign up and at every purchase, with the version of the text and where it came from
CREATE TABLE terms_acceptances (
    id BIGSERIAL PRIMARY KEY,
    user_id UUID REFERENCES users(id) ON DELETE SET NULL,
    email TEXT NOT NULL DEFAULT '',
    kind TEXT NOT NULL CHECK (kind IN ('sign_up', 'purchase')),
    version TEXT NOT NULL,
    detail TEXT NOT NULL DEFAULT '',
    ip TEXT NOT NULL DEFAULT '',
    accepted_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX terms_acceptances_user ON terms_acceptances (user_id);
