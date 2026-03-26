-- A loop holds memory for as long as it runs, so memory over time is what it costs
ALTER TABLE loop_usage ADD COLUMN byte_seconds BIGINT NOT NULL DEFAULT 0;
