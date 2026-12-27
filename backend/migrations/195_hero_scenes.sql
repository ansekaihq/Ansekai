-- The scenes behind the headline of the landing as the admin set them: which ones, in which order, and new ones with their texts. Empty shows the ones that
-- come with this server
ALTER TABLE site_settings ADD COLUMN IF NOT EXISTS hero JSONB NOT NULL DEFAULT '{}';

-- The videos and pictures of new scenes, their bytes are in the file store under the same id
CREATE TABLE IF NOT EXISTS hero_files (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    kind TEXT NOT NULL CHECK (kind IN ('video', 'picture')),
    content_type TEXT NOT NULL,
    size BIGINT NOT NULL,
    etag TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);
