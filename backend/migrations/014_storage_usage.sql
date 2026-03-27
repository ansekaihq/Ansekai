-- What the saved values of a game take, triggers keep this right even when a delete cascades
CREATE TABLE game_storage (
    game_id UUID PRIMARY KEY REFERENCES games (id) ON DELETE CASCADE,
    data_bytes BIGINT NOT NULL DEFAULT 0,
    realtime_bytes BIGINT NOT NULL DEFAULT 0
);

-- A plan covers all games of an account, its row is also what puts writes of an account in one line
ALTER TABLE users ADD COLUMN storage_bytes BIGINT NOT NULL DEFAULT 0;

-- Bytes that game clients moved in a month, only the Realtime Database is paid by traffic
CREATE TABLE realtime_usage (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    read_bytes BIGINT NOT NULL DEFAULT 0,
    write_bytes BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, month)
);

CREATE FUNCTION add_storage(game UUID, data_change BIGINT, realtime_change BIGINT) RETURNS void AS $$
DECLARE
    owner UUID;
BEGIN
    SELECT owner_id INTO owner FROM games WHERE id = game;

    -- The game itself is going, leave_storage already took its bytes away
    IF NOT FOUND THEN
        RETURN;
    END IF;

    INSERT INTO game_storage AS current (game_id, data_bytes, realtime_bytes) VALUES (game, data_change, realtime_change)
    ON CONFLICT (game_id) DO UPDATE SET data_bytes = current.data_bytes + data_change, realtime_bytes = current.realtime_bytes + realtime_change;

    UPDATE users SET storage_bytes = storage_bytes + data_change + realtime_change WHERE id = owner;
END;
$$ LANGUAGE plpgsql;

CREATE FUNCTION count_player_data() RETURNS trigger AS $$
DECLARE
    added BIGINT := CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE octet_length(NEW.key) + octet_length(NEW.value::text) END;
    removed BIGINT := CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE octet_length(OLD.key) + octet_length(OLD.value::text) END;
BEGIN
    PERFORM add_storage(COALESCE(NEW.game_id, OLD.game_id), added - removed, 0);
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE FUNCTION count_realtime_nodes() RETURNS trigger AS $$
DECLARE
    added BIGINT := CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE octet_length(NEW.path) + octet_length(NEW.value::text) END;
    removed BIGINT := CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE octet_length(OLD.path) + octet_length(OLD.value::text) END;
BEGIN
    PERFORM add_storage(COALESCE(NEW.game_id, OLD.game_id), 0, added - removed);
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE FUNCTION leave_storage() RETURNS trigger AS $$
BEGIN
    UPDATE users SET storage_bytes = storage_bytes - COALESCE((SELECT data_bytes + realtime_bytes FROM game_storage WHERE game_id = OLD.id), 0)
    WHERE id = OLD.owner_id;

    RETURN OLD;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER player_data_storage AFTER INSERT OR UPDATE OR DELETE ON player_data FOR EACH ROW EXECUTE FUNCTION count_player_data();
CREATE TRIGGER realtime_nodes_storage AFTER INSERT OR UPDATE OR DELETE ON realtime_nodes FOR EACH ROW EXECUTE FUNCTION count_realtime_nodes();
CREATE TRIGGER games_storage BEFORE DELETE ON games FOR EACH ROW EXECUTE FUNCTION leave_storage();

-- Values that were saved before this table
INSERT INTO game_storage (game_id, data_bytes, realtime_bytes)
SELECT g.id,
       COALESCE((SELECT sum(octet_length(key) + octet_length(value::text)) FROM player_data WHERE game_id = g.id), 0),
       COALESCE((SELECT sum(octet_length(path) + octet_length(value::text)) FROM realtime_nodes WHERE game_id = g.id), 0)
FROM games g;

UPDATE users u SET storage_bytes = COALESCE((SELECT sum(s.data_bytes + s.realtime_bytes) FROM game_storage s JOIN games g ON g.id = s.game_id WHERE g.owner_id = u.id), 0);
