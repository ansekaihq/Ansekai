-- What a game used on each day, beside its months: the page Costs shows when something got expensive. Loops and rooms apart, the bill counts them as one
CREATE TABLE usage_days (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    day DATE NOT NULL, -- In UTC, like the months
    read_bytes BIGINT NOT NULL DEFAULT 0,
    write_bytes BIGINT NOT NULL DEFAULT 0,
    download_bytes BIGINT NOT NULL DEFAULT 0,
    runs BIGINT NOT NULL DEFAULT 0,
    plugin_cpu_micros BIGINT NOT NULL DEFAULT 0,
    plugin_byte_seconds BIGINT NOT NULL DEFAULT 0,
    loop_ticks BIGINT NOT NULL DEFAULT 0,
    loop_cpu_micros BIGINT NOT NULL DEFAULT 0,
    loop_byte_seconds BIGINT NOT NULL DEFAULT 0,
    room_ticks BIGINT NOT NULL DEFAULT 0,
    room_cpu_micros BIGINT NOT NULL DEFAULT 0,
    room_byte_seconds BIGINT NOT NULL DEFAULT 0,
    PRIMARY KEY (game_id, day)
);

-- The old ones go by their day
CREATE INDEX usage_days_day ON usage_days (day);
