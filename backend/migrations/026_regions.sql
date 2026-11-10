-- Every server is in a region, every game lives on one server of one region for life, docs/cluster.md
ALTER TABLE site_settings ADD COLUMN region TEXT NOT NULL DEFAULT '';
ALTER TABLE network_members ADD COLUMN region TEXT NOT NULL DEFAULT '';

-- The main knows the home of every game, a node only holds its own
ALTER TABLE games ADD COLUMN home TEXT NOT NULL DEFAULT ''; -- Name of the member that holds it, empty means this server
ALTER TABLE games ADD COLUMN region TEXT NOT NULL DEFAULT '';
CREATE INDEX games_home ON games (home);
