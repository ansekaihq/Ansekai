-- Kumi draws server code as nodes: the panel keeps the graph here and saves the Luau it makes from it as the source
-- Null is code written by hand, a version keeps the graph it was published with
ALTER TABLE plugins ADD COLUMN IF NOT EXISTS graph JSONB;
ALTER TABLE plugin_versions ADD COLUMN IF NOT EXISTS graph JSONB;
ALTER TABLE loops ADD COLUMN IF NOT EXISTS graph JSONB;
ALTER TABLE loop_versions ADD COLUMN IF NOT EXISTS graph JSONB;
ALTER TABLE room_templates ADD COLUMN IF NOT EXISTS graph JSONB;
ALTER TABLE room_template_versions ADD COLUMN IF NOT EXISTS graph JSONB;
