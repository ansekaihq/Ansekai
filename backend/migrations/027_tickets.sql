-- Only the main signs tickets, members check them with its public key, docs/cluster.md
ALTER TABLE site_settings ADD COLUMN ticket_public TEXT NOT NULL DEFAULT '';
ALTER TABLE site_settings ADD COLUMN ticket_private TEXT NOT NULL DEFAULT ''; -- Empty on every server but the main

-- A game on another server waits as pending until its home wrote it too
ALTER TABLE games ADD COLUMN state TEXT NOT NULL DEFAULT 'ready' CHECK (state IN ('pending', 'ready'));
CREATE INDEX games_pending ON games (created_at) WHERE state = 'pending';
