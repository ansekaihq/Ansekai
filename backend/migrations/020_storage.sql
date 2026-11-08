-- Files of the Storage module, the bytes live in Kakuhou and the id never changes, even when the bytes are replaced
CREATE TABLE storage_files (
    id UUID PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    owner_id UUID REFERENCES players (id) ON DELETE CASCADE, -- Empty for a file of the panel or of server code
    name TEXT NOT NULL,
    content_type TEXT NOT NULL,
    size BIGINT NOT NULL,
    etag TEXT NOT NULL,
    access TEXT NOT NULL CHECK (access IN ('private', 'players', 'public')),
    object TEXT NOT NULL, -- Key in Kakuhou, every new version of the bytes gets a new one
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX storage_files_game ON storage_files (game_id, created_at DESC, id DESC);
CREATE INDEX storage_files_owner ON storage_files (owner_id, created_at DESC, id DESC) WHERE owner_id IS NOT NULL;

-- Bytes in Kakuhou that nothing points to, a sweep removes them once they are due
-- An upload writes its row first with a late due time, the commit of the file takes it away, so a crash in between leaves nothing behind
CREATE TABLE storage_trash (
    object TEXT PRIMARY KEY,
    due_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX storage_trash_due ON storage_trash (due_at);

-- Files have their own room in a plan, cloud saves stay small and these don't
ALTER TABLE game_storage ADD COLUMN file_bytes BIGINT NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN file_bytes BIGINT NOT NULL DEFAULT 0;

-- Bytes that game clients moved in a month, downloads are what cost money
CREATE TABLE storage_usage (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    download_bytes BIGINT NOT NULL DEFAULT 0,
    upload_bytes BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, month)
);

CREATE FUNCTION count_storage_files() RETURNS trigger AS $$
DECLARE
    game UUID := COALESCE(NEW.game_id, OLD.game_id);
    owner UUID;
    change BIGINT := (CASE WHEN TG_OP = 'DELETE' THEN 0 ELSE NEW.size END) - (CASE WHEN TG_OP = 'INSERT' THEN 0 ELSE OLD.size END);
BEGIN
    -- Old bytes go to the trash right away, a reader that still has them open keeps them alive in Kakuhou
    IF TG_OP = 'DELETE' OR (TG_OP = 'UPDATE' AND NEW.object <> OLD.object) THEN
        INSERT INTO storage_trash (object) VALUES (OLD.object) ON CONFLICT (object) DO UPDATE SET due_at = now();
    END IF;

    SELECT owner_id INTO owner FROM games WHERE id = game;

    -- The game itself is going, leave_storage already took its bytes away
    IF NOT FOUND OR change = 0 THEN
        RETURN NULL;
    END IF;

    INSERT INTO game_storage AS current (game_id, file_bytes) VALUES (game, change)
    ON CONFLICT (game_id) DO UPDATE SET file_bytes = current.file_bytes + change;

    UPDATE users SET file_bytes = file_bytes + change WHERE id = owner;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER storage_files_count AFTER INSERT OR UPDATE OR DELETE ON storage_files FOR EACH ROW EXECUTE FUNCTION count_storage_files();

CREATE OR REPLACE FUNCTION leave_storage() RETURNS trigger AS $$
BEGIN
    UPDATE users SET storage_bytes = storage_bytes - COALESCE((SELECT data_bytes + realtime_bytes FROM game_storage WHERE game_id = OLD.id), 0),
                     file_bytes = file_bytes - COALESCE((SELECT file_bytes FROM game_storage WHERE game_id = OLD.id), 0)
    WHERE id = OLD.owner_id;

    RETURN OLD;
END;
$$ LANGUAGE plpgsql;
