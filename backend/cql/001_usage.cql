-- What an account keeps on each server, only that server writes its row, so rows never fight
-- A server writes the whole number every time, a write that comes twice changes nothing
CREATE TABLE IF NOT EXISTS account_usage (
    account uuid,
    node text,
    storage_bytes bigint, -- Player Data and Realtime Database
    file_bytes bigint,    -- Files of Storage
    updated_at timestamp,
    PRIMARY KEY (account, node)
);

-- The numbers of a month for the bill, again one row for each server
CREATE TABLE IF NOT EXISTS monthly_usage (
    account uuid,
    month text,
    node text,
    runs bigint,
    read_bytes bigint,
    write_bytes bigint,
    download_bytes bigint,
    upload_bytes bigint,
    loop_byte_seconds bigint,
    updated_at timestamp,
    PRIMARY KEY ((account, month), node)
);
