-- Code that a game runs on this server, the draft is what the editor holds
CREATE TABLE plugins (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    enabled BOOLEAN NOT NULL DEFAULT true,
    source TEXT NOT NULL DEFAULT '',
    live_version INTEGER, -- Empty until the first publish
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (game_id, name)
);

-- Every publish stays, going back to one is a single click
CREATE TABLE plugin_versions (
    plugin_id UUID NOT NULL REFERENCES plugins (id) ON DELETE CASCADE,
    version INTEGER NOT NULL,
    source TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (plugin_id, version)
);

-- What the live version offers, read from the code at publish
CREATE TABLE plugin_handlers (
    plugin_id UUID NOT NULL REFERENCES plugins (id) ON DELETE CASCADE,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    kind TEXT NOT NULL CHECK (kind IN ('rpc', 'hook', 'job')),
    name TEXT NOT NULL,
    public_call BOOLEAN NOT NULL DEFAULT false, -- An rpc that works without a player
    every_seconds INTEGER,
    next_run TIMESTAMPTZ,
    PRIMARY KEY (plugin_id, kind, name)
);

CREATE UNIQUE INDEX plugin_handlers_rpc ON plugin_handlers (game_id, name) WHERE kind = 'rpc';
CREATE INDEX plugin_handlers_hook ON plugin_handlers (game_id, name) WHERE kind = 'hook';
CREATE INDEX plugin_handlers_due ON plugin_handlers (next_run) WHERE kind = 'job';

CREATE TABLE plugin_logs (
    id BIGSERIAL PRIMARY KEY,
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    plugin TEXT NOT NULL,
    failed BOOLEAN NOT NULL DEFAULT false,
    message TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX plugin_logs_game ON plugin_logs (game_id, id DESC);

-- Counted from the first day, a price can come later without losing the history
CREATE TABLE plugin_usage (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    runs BIGINT NOT NULL DEFAULT 0,
    errors BIGINT NOT NULL DEFAULT 0,
    micros BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, month)
);
