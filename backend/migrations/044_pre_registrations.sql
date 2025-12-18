-- With pre-registration on, a sign up waits here until the admin lets it in
ALTER TABLE site_settings ADD COLUMN pre_registration BOOLEAN NOT NULL DEFAULT false;

CREATE TABLE pre_registrations (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    email TEXT NOT NULL UNIQUE,
    display_name TEXT NOT NULL,
    password_hash TEXT,      -- Of the form, it becomes the password of the account, gone once the account is made
    google_id TEXT UNIQUE,   -- Someone who came with Google signs in with Google later
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'approved', 'rejected')),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    decided_at TIMESTAMPTZ,
    CHECK (password_hash IS NOT NULL OR google_id IS NOT NULL OR status <> 'pending')
);

CREATE INDEX pre_registrations_status ON pre_registrations (status, created_at DESC);
