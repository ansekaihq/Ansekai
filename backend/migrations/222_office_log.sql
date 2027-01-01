-- What changes in the tables of a main, line by line, on the main alone: accounts, plans, payments, the settings of the site. A mistake there is taken back
-- out of it with `ansekai --undo`. Which tables and columns go in stands in office/tables.cpp, the server makes the triggers from it once it is a main.
-- Every table here belongs to the server that writes it: a backup leaves their rows out, and a database out of a copy begins a new log
CREATE SCHEMA IF NOT EXISTS office;

-- May the triggers write a line. The server lengthens the time while it takes the lines away. One that is stopped, or an older release that knows nothing of
-- the log, lets it run out, so lines never pile up with nobody there
CREATE TABLE office.log_word (
    one BOOLEAN PRIMARY KEY DEFAULT true CHECK (one),
    until TIMESTAMPTZ NOT NULL,
    seen_at TIMESTAMPTZ NOT NULL DEFAULT now(),        -- When the server last lengthened it
    lost BIGINT NOT NULL DEFAULT 0,                    -- How far office.log_lost was at the last look
    why TEXT NOT NULL DEFAULT ''                       -- Why it is off
);

-- A trigger that can't write its line moves this one: a sequence needs no row, waits for nobody and stays moved when the transaction goes
CREATE SEQUENCE office.log_lost MINVALUE 0 START 0;

-- Lines without a number, written in the transaction of the change. A line may be saved before one with a smaller id, so they get their place later, by one
-- process alone, once they are there for everybody
CREATE TABLE office.log_fresh (
    id BIGINT GENERATED ALWAYS AS IDENTITY,
    at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(),
    step XID8 NOT NULL DEFAULT pg_current_xact_id(),   -- The transaction, what went in one go belongs together
    name TEXT NOT NULL,                                -- The table
    op TEXT NOT NULL CHECK (op IN ('i', 'u', 'd')),
    key JSONB NOT NULL,
    was JSONB,                                         -- Before: the whole row of one that goes, the columns that changed of one that stays
    now JSONB,
    kept JSONB                                         -- Password hashes and the like of a row that goes, everywhere else stands a mark of them
) WITH (autovacuum_vacuum_scale_factor = 0, autovacuum_vacuum_threshold = 5000);

CREATE TABLE office.log_lines (
    batch BIGINT NOT NULL,
    id BIGINT NOT NULL,
    at TIMESTAMPTZ NOT NULL,
    step XID8 NOT NULL,
    name TEXT NOT NULL,
    op TEXT NOT NULL,
    key JSONB NOT NULL,
    was JSONB,
    now JSONB,
    kept JSONB,
    mark BYTEA NOT NULL,                               -- The hash of the line
    PRIMARY KEY (batch, id)
) WITH (autovacuum_vacuum_scale_factor = 0.02);

CREATE INDEX log_lines_name ON office.log_lines (name, at);

-- The lines of about a second in one pack. The chain is a hash over the pack before and the lines of this one
CREATE TABLE office.log_batches (
    batch BIGINT PRIMARY KEY,
    number BIGINT NOT NULL,                            -- The number of the office
    at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(),
    lines BIGINT NOT NULL,
    bytes BIGINT NOT NULL,
    chain TEXT NOT NULL,
    away_since TIMESTAMPTZ                             -- The log wasn't on from here to `at`, what changed then isn't in it. With lines it was on and couldn't write so many
);

-- What the tables must look like after all lines: for every row how often it is there and a sum over its columns, none of its values. Each night the
-- tables are compared with it
CREATE TABLE office.log_shadow (
    name TEXT NOT NULL,
    key BIGINT NOT NULL,
    n BIGINT NOT NULL,
    sum BIGINT NOT NULL,
    PRIMARY KEY (name, key)
);

CREATE INDEX log_shadow_wrong ON office.log_shadow (name) WHERE n <= 0;

-- For what the triggers of a table were made, and whether its shadow is there
CREATE TABLE office.log_armed (
    name TEXT PRIMARY KEY,
    mark TEXT NOT NULL,
    copied TEXT NOT NULL DEFAULT '',                   -- The mark it was copied under, an older one means that it has to be copied again
    missed BIGINT NOT NULL DEFAULT 0,                  -- Rows that weren't what the lines said, until the admins heard of it
    compared_at TIMESTAMPTZ
);
