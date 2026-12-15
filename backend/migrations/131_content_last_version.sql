-- A deleted version never gives its number to the next publish
ALTER TABLE content_settings ADD COLUMN last_version INTEGER NOT NULL DEFAULT 0;

UPDATE content_settings s SET last_version = GREATEST(s.live_version, COALESCE((SELECT max(version) FROM content_versions v WHERE v.game_id = s.game_id), 0));

UPDATE docs SET body = replace(body,
    E'Any of the last 50 versions can be made live again, the draft keeps your newest edits.',
    E'Any of the last 50 versions can be made live again, the draft keeps your newest edits. A version that isn''t live can be deleted, its number is never used again.')
WHERE slug = 'content';
