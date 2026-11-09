-- How this server presents itself, there is only one row
-- Until setup is done only requests from this machine are answered
CREATE TABLE site_settings (
    id BOOLEAN PRIMARY KEY DEFAULT true CHECK (id),
    setup_done BOOLEAN NOT NULL DEFAULT false,
    language TEXT NOT NULL DEFAULT 'en' CHECK (language IN ('en', 'tr')),
    public BOOLEAN NOT NULL DEFAULT false, -- False keeps the site and the panel on this machine, games still reach their API
    landing BOOLEAN NOT NULL DEFAULT false,
    sign_in BOOLEAN NOT NULL DEFAULT true, -- The admin can always sign in
    sign_up BOOLEAN NOT NULL DEFAULT true,
    admin_path TEXT NOT NULL DEFAULT '', -- The admin side lives here, a guess gets a 404 like any missing page
    content JSONB NOT NULL DEFAULT '{}' -- Changes to the landing page, one object for each language
);

INSERT INTO site_settings DEFAULT VALUES;

-- The admin signs in with a name instead of an email
ALTER TABLE users ALTER COLUMN email DROP NOT NULL;
ALTER TABLE users ADD COLUMN username TEXT UNIQUE;
ALTER TABLE users ADD COLUMN is_admin BOOLEAN NOT NULL DEFAULT false;
ALTER TABLE users ADD CONSTRAINT users_email_or_username CHECK (email IS NOT NULL OR username IS NOT NULL);
