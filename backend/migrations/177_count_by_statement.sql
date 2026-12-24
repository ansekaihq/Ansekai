-- What waits in the trash says whose it is and how big, so a game can only have so much there and the biggest go first when the disk is short.
-- Rows without a size get it from the store
ALTER TABLE storage_trash ADD COLUMN bytes BIGINT;
ALTER TABLE storage_trash ADD COLUMN game TEXT NOT NULL GENERATED ALWAYS AS (split_part(object, '/', CASE WHEN object LIKE 'worlds/%' THEN 2 ELSE 1 END)) STORED;

CREATE INDEX storage_trash_unknown ON storage_trash (due_at) WHERE bytes IS NULL;

-- What a game takes is counted once for each statement and not once for each row. A statement that deleted many rows changed the same two counters for
-- every one of them, and each change was a little slower than the one before it

-- Every game has its counters from its first moment. Whoever writes takes their row before any other, and a row that isn't there yet can't be taken
INSERT INTO game_storage (game_id) SELECT id FROM games ON CONFLICT (game_id) DO NOTHING;

CREATE FUNCTION start_counters() RETURNS trigger AS $$
BEGIN
    INSERT INTO game_storage (game_id) VALUES (NEW.id) ON CONFLICT (game_id) DO NOTHING;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER games_counters AFTER INSERT ON games FOR EACH ROW EXECUTE FUNCTION start_counters();

CREATE FUNCTION add_file_storage(game UUID, change BIGINT) RETURNS void AS $$
DECLARE
    owner UUID;
BEGIN
    SELECT owner_id INTO owner FROM games WHERE id = game;

    -- The game itself is going, leave_storage already took its bytes away
    IF NOT FOUND OR change = 0 THEN
        RETURN;
    END IF;

    INSERT INTO game_storage AS current (game_id, file_bytes) VALUES (game, change)
    ON CONFLICT (game_id) DO UPDATE SET file_bytes = current.file_bytes + change;

    UPDATE users SET file_bytes = file_bytes + change WHERE id = owner;
END;
$$ LANGUAGE plpgsql;

-- Written one row at a time by every player, there the count of a row is the cheaper one
DROP TRIGGER player_data_storage ON player_data;
CREATE TRIGGER player_data_storage AFTER INSERT OR UPDATE ON player_data FOR EACH ROW EXECUTE FUNCTION count_player_data();

CREATE FUNCTION player_data_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, -sum(octet_length(key) + octet_length(value::text))::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_storage(part.game_id, part.change, 0);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER player_data_removed AFTER DELETE ON player_data REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION player_data_removed();

-- Written one row at a time by every player, there the count of a row is the cheaper one
DROP TRIGGER realtime_nodes_storage ON realtime_nodes;
CREATE TRIGGER realtime_nodes_storage AFTER INSERT OR UPDATE ON realtime_nodes FOR EACH ROW EXECUTE FUNCTION count_realtime_nodes();

CREATE FUNCTION realtime_nodes_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, -sum(octet_length(path) + octet_length(value::text))::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_storage(part.game_id, 0, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER realtime_nodes_removed AFTER DELETE ON realtime_nodes REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION realtime_nodes_removed();

DROP TRIGGER content_texts_storage ON content_texts;
DROP FUNCTION count_content_texts();

CREATE FUNCTION content_texts_added() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(octet_length(key) + octet_length("values"::text))::bigint AS change FROM added GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_texts_added AFTER INSERT ON content_texts REFERENCING NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_texts_added();

CREATE FUNCTION content_texts_changed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(bytes)::bigint AS change
                FROM (SELECT game_id, octet_length(key) + octet_length("values"::text) AS bytes FROM added UNION ALL SELECT game_id, -(octet_length(key) + octet_length("values"::text)) FROM removed) AS both_sides
                GROUP BY game_id ORDER BY game_id
    LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_texts_changed AFTER UPDATE ON content_texts REFERENCING OLD TABLE AS removed NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_texts_changed();

CREATE FUNCTION content_texts_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, -sum(octet_length(key) + octet_length("values"::text))::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_texts_removed AFTER DELETE ON content_texts REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION content_texts_removed();

DROP TRIGGER content_config_storage ON content_config;
DROP FUNCTION count_content_config();

CREATE FUNCTION content_config_added() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(octet_length(key) + octet_length(value::text))::bigint AS change FROM added GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_config_added AFTER INSERT ON content_config REFERENCING NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_config_added();

CREATE FUNCTION content_config_changed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(bytes)::bigint AS change
                FROM (SELECT game_id, octet_length(key) + octet_length(value::text) AS bytes FROM added UNION ALL SELECT game_id, -(octet_length(key) + octet_length(value::text)) FROM removed) AS both_sides
                GROUP BY game_id ORDER BY game_id
    LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_config_changed AFTER UPDATE ON content_config REFERENCING OLD TABLE AS removed NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_config_changed();

CREATE FUNCTION content_config_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, -sum(octet_length(key) + octet_length(value::text))::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_config_removed AFTER DELETE ON content_config REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION content_config_removed();

DROP TRIGGER content_bundles_storage ON content_bundles;
DROP FUNCTION count_content_bundles();

CREATE FUNCTION content_bundles_added() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(octet_length(body))::bigint AS change FROM added GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_bundles_added AFTER INSERT ON content_bundles REFERENCING NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_bundles_added();

CREATE FUNCTION content_bundles_changed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(bytes)::bigint AS change
                FROM (SELECT game_id, octet_length(body) AS bytes FROM added UNION ALL SELECT game_id, -(octet_length(body)) FROM removed) AS both_sides
                GROUP BY game_id ORDER BY game_id
    LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_bundles_changed AFTER UPDATE ON content_bundles REFERENCING OLD TABLE AS removed NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION content_bundles_changed();

CREATE FUNCTION content_bundles_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, -sum(octet_length(body))::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_content_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER content_bundles_removed AFTER DELETE ON content_bundles REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION content_bundles_removed();

DROP TRIGGER storage_files_count ON storage_files;
DROP FUNCTION count_storage_files();

CREATE FUNCTION storage_files_added() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(size)::bigint AS change FROM added GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_file_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER storage_files_added AFTER INSERT ON storage_files REFERENCING NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION storage_files_added();

CREATE FUNCTION storage_files_changed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    INSERT INTO storage_trash (object, bytes) SELECT DISTINCT ON (removed.object) removed.object, removed.size FROM removed JOIN added USING (id)
    WHERE added.object <> removed.object
    ON CONFLICT (object) DO UPDATE SET due_at = now(), bytes = excluded.bytes;

    FOR part IN SELECT game_id, sum(bytes)::bigint AS change
                FROM (SELECT game_id, size AS bytes FROM added UNION ALL SELECT game_id, -(size) FROM removed) AS both_sides
                GROUP BY game_id ORDER BY game_id
    LOOP
        PERFORM add_file_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER storage_files_changed AFTER UPDATE ON storage_files REFERENCING OLD TABLE AS removed NEW TABLE AS added FOR EACH STATEMENT EXECUTE FUNCTION storage_files_changed();

CREATE FUNCTION storage_files_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    -- Old bytes go to the trash right away, a reader that still has them open keeps them alive in Kura
    INSERT INTO storage_trash (object, bytes) SELECT DISTINCT ON (object) object, size FROM removed
    ON CONFLICT (object) DO UPDATE SET due_at = now(), bytes = excluded.bytes;

    FOR part IN SELECT game_id, -sum(size)::bigint AS change FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_file_storage(part.game_id, part.change);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER storage_files_removed AFTER DELETE ON storage_files REFERENCING OLD TABLE AS removed FOR EACH STATEMENT EXECUTE FUNCTION storage_files_removed();
