-- The main takes a new release to its nodes by itself: one node first, then a few at once, docs/cluster.md tells how
-- Every release the main signs has one rollout, a newer release replaces the one that still goes on
CREATE TABLE rollouts (
    sequence BIGINT PRIMARY KEY, -- Of the manifest, the nodes may take a newer one
    version TEXT NOT NULL,
    state TEXT NOT NULL DEFAULT 'running' CHECK (state IN ('running', 'paused', 'failed', 'done', 'replaced')),
    wave INTEGER NOT NULL DEFAULT 5,             -- How many nodes take it at once after the first
    canary_minutes INTEGER NOT NULL DEFAULT 30,  -- How long the first node runs it before the others start
    started_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    finished_at TIMESTAMPTZ
);

CREATE TABLE rollout_members (
    sequence BIGINT NOT NULL REFERENCES rollouts ON DELETE CASCADE,
    name TEXT NOT NULL,
    position INTEGER NOT NULL, -- The first one is the canary, the node with the fewest games
    state TEXT NOT NULL DEFAULT 'waiting' CHECK (state IN ('waiting', 'asked', 'done', 'failed', 'skipped')),
    progress TEXT NOT NULL DEFAULT '', -- What the node said it does: checking, draining or installing
    message TEXT NOT NULL DEFAULT '',  -- Why it failed, or why it can't be asked now
    ask_id BIGINT NOT NULL DEFAULT 0,  -- The node answers with it, an old state of an earlier ask isn't taken for this one
    asked_at TIMESTAMPTZ,
    finished_at TIMESTAMPTZ,
    PRIMARY KEY (sequence, name)
);
