-- How members call each other, the main picks it and the members learn it with the key of gossip
ALTER TABLE site_settings ADD COLUMN peer_transport TEXT NOT NULL DEFAULT 'tcp' CHECK (peer_transport IN ('http', 'tcp', 'quic'));
