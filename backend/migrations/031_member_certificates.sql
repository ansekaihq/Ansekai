-- Only members that the main signed belong to the network, and the main can take one out, docs/cluster.md
ALTER TABLE network_members ADD COLUMN certificate TEXT NOT NULL DEFAULT ''; -- Signed by the main: name, role, region and time, as JSON
ALTER TABLE network_members ADD COLUMN secret TEXT NOT NULL DEFAULT '';      -- Only on the main: a member proves who it is with it
ALTER TABLE site_settings ADD COLUMN certificate TEXT NOT NULL DEFAULT '';   -- The certificate of this server
ALTER TABLE site_settings ADD COLUMN member_secret TEXT NOT NULL DEFAULT ''; -- What this server proves itself with to the main

-- Names the main took out, nobody admits or hears them again
CREATE TABLE network_removed (
    name TEXT PRIMARY KEY,
    removed_at TIMESTAMPTZ NOT NULL DEFAULT now()
);
