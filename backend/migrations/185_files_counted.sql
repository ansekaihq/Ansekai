-- The files of a game beside their bytes: an empty file takes no bytes and still a row and a name in the store, and the limit of an account counts the
-- files of all of its games, also of the deleted ones until they are gone
-- An older server that still runs beside this takes the two in either order. So the second one is given up before PostgreSQL ends somebody's upload for it,
-- and the whole file is tried again a moment later
LOCK TABLE game_storage IN ACCESS EXCLUSIVE MODE;
SET LOCAL lock_timeout = '300ms';
LOCK TABLE storage_files IN SHARE ROW EXCLUSIVE MODE;

ALTER TABLE game_storage ADD COLUMN files BIGINT NOT NULL DEFAULT 0;

UPDATE game_storage s SET files = counted.files FROM (SELECT game_id, count(*) AS files FROM storage_files GROUP BY game_id) AS counted WHERE counted.game_id = s.game_id;

CREATE FUNCTION add_files(game UUID, change BIGINT, count BIGINT) RETURNS void AS $$
BEGIN
    -- The game itself is going, its counters go with it
    IF NOT EXISTS (SELECT 1 FROM games WHERE id = game) THEN
        RETURN;
    END IF;

    INSERT INTO game_storage AS current (game_id, files) VALUES (game, count)
    ON CONFLICT (game_id) DO UPDATE SET files = current.files + count;

    PERFORM add_file_storage(game, change);
END;
$$ LANGUAGE plpgsql;

CREATE OR REPLACE FUNCTION storage_files_added() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    FOR part IN SELECT game_id, sum(size)::bigint AS change, count(*) AS files FROM added GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_files(part.game_id, part.change, part.files);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE OR REPLACE FUNCTION storage_files_removed() RETURNS trigger AS $$
DECLARE
    part RECORD;
BEGIN
    -- Old bytes go to the trash right away, a reader that still has them open keeps them alive in Kura
    INSERT INTO storage_trash (object, bytes) SELECT DISTINCT ON (object) object, size FROM removed
    ON CONFLICT (object) DO UPDATE SET due_at = now(), bytes = excluded.bytes;

    FOR part IN SELECT game_id, -sum(size)::bigint AS change, count(*) AS files FROM removed GROUP BY game_id ORDER BY game_id LOOP
        PERFORM add_files(part.game_id, part.change, -part.files);
    END LOOP;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;
