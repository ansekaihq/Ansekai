-- The last number this server told the others that it is alive with. The next start goes on from it: a clock that was ahead and went back
-- would give a smaller one, and the others take only a higher one from a member they think is down
ALTER TABLE site_settings ADD COLUMN gossip_incarnation BIGINT NOT NULL DEFAULT 0;
