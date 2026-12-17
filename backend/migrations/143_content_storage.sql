-- Content counts in the cloud saves like Player Data: the texts and config of the draft and the bundles of every kept version.
-- 5000 texts in 50 languages and 50 versions of 2 MB bundles in each language could put gigabytes in PostgreSQL that no plan paid for
ALTER TABLE game_storage ADD COLUMN IF NOT EXISTS content_bytes BIGINT NOT NULL DEFAULT 0;

CREATE OR REPLACE FUNCTION add_content_storage(game UUID, change BIGINT) RETURNS void AS $$
DECLARE
    owner UUID;
BEGIN
    SELECT owner_id INTO owner FROM games WHERE id = game;

    -- The game itself is going, leave_storage already took its bytes away
    IF NOT FOUND OR change = 0 THEN
        RETURN;
    END IF;

    INSERT INTO game_storage AS current (game_id, content_bytes) VALUES (game, change)
    ON CONFLICT (game_id) DO UPDATE SET content_bytes = current.content_bytes + change;

    UPDATE users SET storage_bytes = storage_bytes + change WHERE id = owner;
END;
$$ LANGUAGE plpgsql;

CREATE OR REPLACE FUNCTION count_content_texts() RETURNS trigger AS $$
DECLARE
    added BIGINT := CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE octet_length(NEW.key) + octet_length(NEW."values"::text) END;
    removed BIGINT := CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE octet_length(OLD.key) + octet_length(OLD."values"::text) END;
BEGIN
    PERFORM add_content_storage(COALESCE(NEW.game_id, OLD.game_id), added - removed);
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE OR REPLACE FUNCTION count_content_config() RETURNS trigger AS $$
DECLARE
    added BIGINT := CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE octet_length(NEW.key) + octet_length(NEW.value::text) END;
    removed BIGINT := CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE octet_length(OLD.key) + octet_length(OLD.value::text) END;
BEGIN
    PERFORM add_content_storage(COALESCE(NEW.game_id, OLD.game_id), added - removed);
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE OR REPLACE FUNCTION count_content_bundles() RETURNS trigger AS $$
DECLARE
    added BIGINT := CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE octet_length(NEW.body) END;
    removed BIGINT := CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE octet_length(OLD.body) END;
BEGIN
    PERFORM add_content_storage(COALESCE(NEW.game_id, OLD.game_id), added - removed);
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS content_texts_storage ON content_texts;
CREATE TRIGGER content_texts_storage AFTER INSERT OR UPDATE OR DELETE ON content_texts FOR EACH ROW EXECUTE FUNCTION count_content_texts();
DROP TRIGGER IF EXISTS content_config_storage ON content_config;
CREATE TRIGGER content_config_storage AFTER INSERT OR UPDATE OR DELETE ON content_config FOR EACH ROW EXECUTE FUNCTION count_content_config();
DROP TRIGGER IF EXISTS content_bundles_storage ON content_bundles;
CREATE TRIGGER content_bundles_storage AFTER INSERT OR UPDATE OR DELETE ON content_bundles FOR EACH ROW EXECUTE FUNCTION count_content_bundles();

CREATE OR REPLACE FUNCTION leave_storage() RETURNS trigger AS $$
BEGIN
    UPDATE users SET storage_bytes = storage_bytes - COALESCE((SELECT data_bytes + realtime_bytes + content_bytes FROM game_storage WHERE game_id = OLD.id), 0),
                     file_bytes = file_bytes - COALESCE((SELECT file_bytes FROM game_storage WHERE game_id = OLD.id), 0)
    WHERE id = OLD.owner_id;

    RETURN OLD;
END;
$$ LANGUAGE plpgsql;

-- What content games kept before this
INSERT INTO game_storage AS current (game_id, content_bytes)
SELECT g.id,
       COALESCE((SELECT sum(octet_length(key) + octet_length("values"::text)) FROM content_texts WHERE game_id = g.id), 0) +
       COALESCE((SELECT sum(octet_length(key) + octet_length(value::text)) FROM content_config WHERE game_id = g.id), 0) +
       COALESCE((SELECT sum(octet_length(body)) FROM content_bundles WHERE game_id = g.id), 0)
FROM games g
ON CONFLICT (game_id) DO UPDATE SET content_bytes = EXCLUDED.content_bytes;

UPDATE users u SET storage_bytes = COALESCE((SELECT sum(s.data_bytes + s.realtime_bytes + s.content_bytes) FROM game_storage s JOIN games g ON g.id = s.game_id WHERE g.owner_id = u.id), 0);
