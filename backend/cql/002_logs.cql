-- Lines that plugins and loops print, a day of a game in one partition so no partition grows without end
-- They go away by themselves after 30 days, compaction drops a whole day at once
CREATE TABLE IF NOT EXISTS game_logs (
    game uuid,
    source text, -- plugin or loop
    day text,    -- YYYY-MM-DD in UTC
    at timeuuid,
    name text,   -- The plugin or the loop
    failed boolean,
    message text,
    PRIMARY KEY ((game, source, day), at)
) WITH CLUSTERING ORDER BY (at DESC)
  AND default_time_to_live = 2592000
  AND compaction = {'class': 'TimeWindowCompactionStrategy', 'compaction_window_unit': 'DAYS', 'compaction_window_size': 1};
