-- Loops and plugins pay for the time the CPU really ran, plugins for their memory over time too
ALTER TABLE plugin_usage ADD COLUMN cpu_micros BIGINT NOT NULL DEFAULT 0;
ALTER TABLE plugin_usage ADD COLUMN byte_seconds BIGINT NOT NULL DEFAULT 0;
ALTER TABLE loop_usage ADD COLUMN cpu_micros BIGINT NOT NULL DEFAULT 0;
