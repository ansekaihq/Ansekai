-- The still collision of a level, a room template names one and its rooms open with it
-- One that came from an engine is locked, the panel only shows it and a new export is a new version
CREATE TABLE worlds (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    engine TEXT NOT NULL CHECK (engine IN ('panel', 'unity', 'godot')),
    version INTEGER NOT NULL DEFAULT 0, -- The newest version, 0 before the first
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, name)
);

-- A version is one file in Kura under worlds/<game>/<hash>, versions with the same bytes share it
CREATE TABLE world_versions (
    world_id UUID NOT NULL REFERENCES worlds (id) ON DELETE CASCADE,
    version INTEGER NOT NULL,
    game_id UUID NOT NULL,
    hash TEXT NOT NULL,
    size BIGINT NOT NULL,
    bodies INTEGER NOT NULL,
    triangles BIGINT NOT NULL,
    source JSONB NOT NULL DEFAULT '{}',
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (world_id, version)
);

CREATE INDEX world_versions_hash ON world_versions (game_id, hash);

-- The last version that used a file sends it to the trash of the files, the sweep removes it from Kura
CREATE FUNCTION world_file_gone() RETURNS trigger AS $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM world_versions WHERE game_id = OLD.game_id AND hash = OLD.hash) THEN
        INSERT INTO storage_trash (object) VALUES ('worlds/' || OLD.game_id || '/' || OLD.hash) ON CONFLICT (object) DO UPDATE SET due_at = now();
    END IF;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER world_versions_gone AFTER DELETE ON world_versions FOR EACH ROW EXECUTE FUNCTION world_file_gone();
