-- The status of the network: every region counts its checked and its down minutes per day, incidents explain them
CREATE TABLE status_days (
    region TEXT NOT NULL,
    day DATE NOT NULL,
    checked INTEGER NOT NULL DEFAULT 0,
    down INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (region, day)
);

-- An outage opens by itself when a region has no server that answers, the admin writes the others and the notes
CREATE TABLE incidents (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    kind TEXT NOT NULL CHECK (kind IN ('outage', 'maintenance', 'notice')),
    cause TEXT NOT NULL DEFAULT '' CHECK (cause IN ('', 'region_down', 'stopped')),
    title TEXT NOT NULL DEFAULT '',
    body TEXT NOT NULL DEFAULT '',
    region TEXT NOT NULL DEFAULT '',
    started_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    ended_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX incidents_started ON incidents (started_at DESC);

-- A heartbeat an outside service listens to, and the last minute this server checked, a gap after it is a time it didn't run
ALTER TABLE site_settings ADD COLUMN heartbeat_url TEXT NOT NULL DEFAULT '';
ALTER TABLE site_settings ADD COLUMN status_checked_at TIMESTAMPTZ;
