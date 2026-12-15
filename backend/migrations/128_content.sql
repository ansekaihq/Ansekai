-- Texts in many languages and values of remote config that a game reads at start and changes without a new build
-- The panel edits a draft, a publish turns it into a version that never changes, the game gets the live one
CREATE TABLE content_settings (
    game_id UUID PRIMARY KEY REFERENCES games (id) ON DELETE CASCADE,
    languages TEXT[] NOT NULL DEFAULT '{en}',
    default_language TEXT NOT NULL DEFAULT 'en',
    live_version INTEGER NOT NULL DEFAULT 0, -- 0 while nothing was published
    changed BOOLEAN NOT NULL DEFAULT false   -- The draft was edited since the last publish
);

-- One text of the draft, values holds it in every language as {"en": "Play", "tr": "Oyna"}
CREATE TABLE content_texts (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    key TEXT NOT NULL,
    "values" JSONB NOT NULL DEFAULT '{}',
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, key)
);

-- One value of remote config in the draft
CREATE TABLE content_config (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    key TEXT NOT NULL,
    type TEXT NOT NULL CHECK (type IN ('bool', 'int', 'float', 'string', 'json')),
    value JSONB NOT NULL,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, key)
);

-- What a publish froze, a rollback makes an older one live again
CREATE TABLE content_versions (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    version INTEGER NOT NULL,
    default_language TEXT NOT NULL, -- A client in a language the version doesn't have gets this one
    texts INTEGER NOT NULL,         -- How many keys it had, for the list of the panel
    config INTEGER NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, version)
);

-- The answer a game gets for one language of a version, made once at publish
-- A text missing in a language already holds the one of the default language
CREATE TABLE content_bundles (
    game_id UUID NOT NULL,
    version INTEGER NOT NULL,
    language TEXT NOT NULL,
    body TEXT NOT NULL,
    etag TEXT NOT NULL,
    PRIMARY KEY (game_id, version, language),
    FOREIGN KEY (game_id, version) REFERENCES content_versions (game_id, version) ON DELETE CASCADE
);
