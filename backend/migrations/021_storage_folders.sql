-- Files sit in folders, a folder is a path like avatars/2026 and the root is empty
-- The id of a file stays when it moves, the folder only helps people find it
ALTER TABLE storage_files ADD COLUMN folder TEXT NOT NULL DEFAULT '';

CREATE INDEX storage_files_folder ON storage_files (game_id, folder, created_at DESC, id DESC);

-- A folder lives as long as a file is inside it, the panel can also make one before its first file
CREATE TABLE storage_folders (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    path TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, path)
);
