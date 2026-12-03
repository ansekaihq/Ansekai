-- A program may send its logo when it registers, the consent page shows it next to its name
ALTER TABLE oauth_clients ADD COLUMN logo_uri TEXT;
