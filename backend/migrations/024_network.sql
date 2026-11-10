-- A server is the main of a network or a node that joined one, docs/cluster.md tells the whole plan
ALTER TABLE site_settings ADD COLUMN role TEXT NOT NULL DEFAULT 'main' CHECK (role IN ('main', 'node'));
ALTER TABLE site_settings ADD COLUMN network_id TEXT NOT NULL DEFAULT '';
ALTER TABLE site_settings ADD COLUMN network_secret TEXT NOT NULL DEFAULT ''; -- Admits new members, the admin can rotate it
ALTER TABLE site_settings ADD COLUMN node_name TEXT NOT NULL DEFAULT ''; -- How the others reach this server, a domain or an address

-- Every member this server heard of, a restart tries them before the seeds of .env
CREATE TABLE network_members (
    name TEXT PRIMARY KEY,
    role TEXT NOT NULL CHECK (role IN ('main', 'node')),
    joined_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    last_seen TIMESTAMPTZ NOT NULL DEFAULT now()
);
