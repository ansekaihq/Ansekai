-- What loops and plugins used in a month on one server, the bill adds every server
-- A table of its own, a column added to monthly_usage couldn't say IF NOT EXISTS
CREATE TABLE IF NOT EXISTS monthly_compute (
    account uuid,
    month text,
    node text,
    ticks bigint,
    loop_cpu_micros bigint,
    plugin_cpu_micros bigint,
    plugin_byte_seconds bigint,
    updated_at timestamp,
    PRIMARY KEY ((account, month), node)
);
