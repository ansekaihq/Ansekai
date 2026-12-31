-- Does a server take new games. The main reads it when it picks the server of a new game, nobody else does. The games that live there go on either way
ALTER TABLE network_members ADD COLUMN takes_games BOOLEAN NOT NULL DEFAULT true;

-- Where a member answered a ping of this server, signed: {"key": "1f2e3d4c5b6a7988", "at": {"203.0.113.7": 1767085200}}. The key is a mark of the key of gossip
-- they talked under, with another key none of the addresses counts. Its firewall keeps them open for a day when the name of the member leads somewhere else
ALTER TABLE network_members ADD COLUMN addresses JSONB NOT NULL DEFAULT '{}';
