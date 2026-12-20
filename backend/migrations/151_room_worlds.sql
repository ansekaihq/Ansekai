-- A template names a world, its rooms open with it; publishing keeps the version the world has then, so a room never changes its level while it runs
ALTER TABLE room_templates ADD COLUMN world_id UUID REFERENCES worlds (id) ON DELETE SET NULL;

-- The world of a published version: the id for the panel, the version and the hash of its file for the rooms
ALTER TABLE room_template_versions ADD COLUMN world_id UUID;
ALTER TABLE room_template_versions ADD COLUMN world_version INTEGER;
ALTER TABLE room_template_versions ADD COLUMN world_hash TEXT;

CREATE INDEX room_template_versions_world ON room_template_versions (world_id, world_version) WHERE world_id IS NOT NULL;
