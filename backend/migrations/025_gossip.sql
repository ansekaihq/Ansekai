-- Members watch each other over UDP, docs/cluster.md tells how
ALTER TABLE site_settings ADD COLUMN gossip_key TEXT NOT NULL DEFAULT ''; -- Signs every packet between members, it doesn't rotate with the key that admits
ALTER TABLE network_members ADD COLUMN gossip_port INTEGER NOT NULL DEFAULT 0; -- 0 until the member tells it
ALTER TABLE network_members ADD COLUMN status TEXT NOT NULL DEFAULT 'alive' CHECK (status IN ('alive', 'suspect', 'dead'));
