-- What the mails of a game look like and say. A developer puts parts together in the panel and never writes HTML, this server makes it. Every save is a new
-- version and none ever changes: a mail that waits keeps the one it was written with
CREATE TABLE IF NOT EXISTS mail_templates (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL CHECK (name ~ '^[a-z0-9][a-z0-9-]{0,39}$'), -- What code calls it
    version INT NOT NULL DEFAULT 1,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, name)
);

CREATE TABLE IF NOT EXISTS mail_template_versions (
    template_id UUID NOT NULL REFERENCES mail_templates (id) ON DELETE CASCADE,
    game_id UUID NOT NULL,
    version INT NOT NULL,
    content JSONB NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (template_id, version)
);

-- Pictures travel inside of the mail, a player who opens it asks no server for anything. Only what a PNG needs to be seen is kept of one
CREATE TABLE IF NOT EXISTS mail_images (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    data BYTEA NOT NULL,
    width INT NOT NULL,
    height INT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS mail_images_game ON mail_images (game_id, created_at);

-- How the mails with codes look, their words are of this server
CREATE TABLE IF NOT EXISTS mail_looks (
    game_id UUID PRIMARY KEY REFERENCES games (id) ON DELETE CASCADE,
    accent TEXT NOT NULL,
    logo UUID REFERENCES mail_images (id) ON DELETE SET NULL
);

ALTER TABLE game_mails ADD COLUMN IF NOT EXISTS template_id UUID;
ALTER TABLE game_mails ADD COLUMN IF NOT EXISTS template_version INT;
ALTER TABLE game_mails ADD COLUMN IF NOT EXISTS params JSONB; -- Gone when the mail is done
