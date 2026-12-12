-- Where the SDKs are published: the latest release on GitHub is the truth, a store that shows an older one is behind
-- Unity has no API for it, the admin types the version that store shows
CREATE TABLE store_listings (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    name TEXT NOT NULL,
    kind TEXT NOT NULL CHECK (kind IN ('npm', 'godot_assetlib', 'godot_store', 'unity')),
    url TEXT NOT NULL,
    github TEXT NOT NULL,                 -- owner/repo whose latest release the store should show
    version TEXT NOT NULL DEFAULT '',     -- What the store shows
    latest TEXT NOT NULL DEFAULT '',      -- The latest release on GitHub
    problem TEXT NOT NULL DEFAULT '',     -- Why the last look failed, empty when it worked
    checked_at TIMESTAMPTZ,
    behind_since TIMESTAMPTZ,             -- Since when the store shows an older version, NULL while it is up to date
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- The servers the admin pays for and where they come from, the cost of one on EC2 comes from AWS by its region
CREATE TABLE servers (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    name TEXT NOT NULL,
    provider TEXT NOT NULL,
    region TEXT NOT NULL DEFAULT '',
    address TEXT NOT NULL DEFAULT '',
    monthly_cost NUMERIC(12, 2) NOT NULL DEFAULT 0 CHECK (monthly_cost >= 0),
    currency TEXT NOT NULL DEFAULT 'USD',
    renews_on DATE,
    panel_url TEXT NOT NULL DEFAULT '',
    notes TEXT NOT NULL DEFAULT '',
    aws_region TEXT NOT NULL DEFAULT '',  -- Like eu-central-1, set for a server on EC2
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- What EC2 cost each day in each region, as Cost Explorer tells it once a day
CREATE TABLE aws_costs (
    day DATE NOT NULL,
    region TEXT NOT NULL,
    amount NUMERIC(14, 4) NOT NULL,
    currency TEXT NOT NULL,
    PRIMARY KEY (day, region)
);

ALTER TABLE site_settings ADD COLUMN aws_costs_checked_at TIMESTAMPTZ;
ALTER TABLE site_settings ADD COLUMN aws_costs_problem TEXT NOT NULL DEFAULT '';
