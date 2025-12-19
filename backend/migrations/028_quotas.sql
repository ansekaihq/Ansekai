-- An account with games on many servers gets a share of its plan on each one, the main hands them out, docs/cluster.md
CREATE TABLE account_limits (
    user_id UUID PRIMARY KEY REFERENCES users (id) ON DELETE CASCADE,
    storage_bytes BIGINT NOT NULL, -- Player Data and Realtime Database
    file_bytes BIGINT NOT NULL,    -- Files of Storage
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- On the main: what every member reported last about the accounts with games on it
CREATE TABLE node_usage (
    node TEXT NOT NULL,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    storage_bytes BIGINT NOT NULL DEFAULT 0,
    file_bytes BIGINT NOT NULL DEFAULT 0,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (node, user_id)
);

-- On the main: the numbers of a month that go on the bill, a member that was down reports its month when it is back
CREATE TABLE node_monthly (
    node TEXT NOT NULL,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    month DATE NOT NULL,
    runs BIGINT NOT NULL DEFAULT 0,
    read_bytes BIGINT NOT NULL DEFAULT 0,
    write_bytes BIGINT NOT NULL DEFAULT 0,
    download_bytes BIGINT NOT NULL DEFAULT 0,
    upload_bytes BIGINT NOT NULL DEFAULT 0,
    loop_byte_seconds BIGINT NOT NULL DEFAULT 0,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (node, user_id, month)
);
