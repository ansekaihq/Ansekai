-- The plans of the server. Until now they were part of the build, the admin makes, sells, stops and deletes them from here on. Every server keeps this table: the
-- main has all plans, a node those of the accounts with a game on it, and hears them with the account. See auth/ARCHITECTURE.md
-- The limits and the price of a plan somebody had stay as they are: the bill reads them for months that are over
CREATE TABLE plans (
    id TEXT PRIMARY KEY CHECK (id ~ '^[a-z][a-z0-9-]{1,23}$' AND id <> 'unlimited'), -- For good, a deleted plan keeps its row and nobody gets its id again
    name TEXT NOT NULL CHECK (char_length(name) BETWEEN 2 AND 24),
    note_en TEXT NOT NULL DEFAULT '' CHECK (char_length(note_en) <= 80),
    note_tr TEXT NOT NULL DEFAULT '' CHECK (char_length(note_tr) <= 80),
    featured BOOLEAN NOT NULL DEFAULT false,
    price_cents BIGINT NOT NULL,         -- A month, in US cents. Only solo costs nothing
    games INT CHECK (games BETWEEN 1 AND 1000),                                 -- Empty for as many as somebody wants
    storage_bytes BIGINT NOT NULL CHECK (storage_bytes BETWEEN 1000000 AND 1000000000000000),
    loops INT NOT NULL CHECK (loops BETWEEN 1 AND 50),
    loop_ticks INT NOT NULL CHECK (loop_ticks BETWEEN 1 AND 60),
    loop_budget_ms INT NOT NULL CHECK (loop_budget_ms BETWEEN 10 AND 1000),
    runs BIGINT NOT NULL CHECK (runs BETWEEN 0 AND 1000000000000),
    file_bytes BIGINT NOT NULL CHECK (file_bytes BETWEEN 1000000 AND 50000000000),
    cache_memory_bytes BIGINT NOT NULL CHECK (cache_memory_bytes BETWEEN 1000000 AND 256000000),
    cache_disk_bytes BIGINT NOT NULL CHECK (cache_disk_bytes >= 1000000),
    rooms INT NOT NULL CHECK (rooms BETWEEN 1 AND 10000),
    room_ticks INT NOT NULL CHECK (room_ticks IN (1, 2, 4, 8, 16, 32, 64, 128)),
    room_budget_ms INT NOT NULL CHECK (room_budget_ms BETWEEN 100 AND 4000),
    room_regions INT NOT NULL CHECK (room_regions BETWEEN 1 AND 100),
    included_cents BIGINT NOT NULL CHECK (included_cents BETWEEN 0 AND 1000000),
    mail_accounts INT CHECK (mail_accounts BETWEEN 1 AND 100),                  -- Empty for as many as a game can have
    mails_a_day INT NOT NULL CHECK (mails_a_day BETWEEN 0 AND 10000),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    stopped_at TIMESTAMPTZ,              -- Sold while it is empty. Who has a stopped plan keeps it, and the admin still gives it
    deleted_at TIMESTAMPTZ,              -- Nobody has it any more. Bills and the history of accounts still find it here
    CHECK (file_bytes <= storage_bytes AND cache_disk_bytes <= storage_bytes),
    CHECK (CASE WHEN id = 'solo' THEN price_cents = 0 AND stopped_at IS NULL AND deleted_at IS NULL ELSE price_cents BETWEEN 100 AND 1000000 END),
    CHECK (deleted_at IS NULL OR stopped_at IS NOT NULL)
);

-- No unique index over the names: a node never hears that a plan was deleted, and the next one may have its name

INSERT INTO plans (id, name, note_en, note_tr, featured, price_cents, games, storage_bytes, loops, loop_ticks, loop_budget_ms, runs, file_bytes, cache_memory_bytes,
                   cache_disk_bytes, rooms, room_ticks, room_budget_ms, room_regions, included_cents, mail_accounts, mails_a_day)
VALUES
    ('solo', 'Solo', 'For your first game', 'İlk oyunun için', false, 0, 1, 1000000000, 1, 5, 50, 1000000, 50000000, 1000000, 50000000, 5, 8, 500, 1, 200, 1, 0),
    ('studio', 'Studio', '', '', true, 4900, 5, 50000000000, 5, 20, 200, 10000000, 1000000000, 32000000, 500000000, 100, 32, 2000, 3, 2000, 5, 1000),
    ('live', 'Live', '', '', false, 29900, NULL, 500000000000, 20, 60, 1000, 100000000, 5000000000, 256000000, 5000000000, 1000, 128, 4000, 10, 7500, NULL, 10000);

-- An account may have any plan of the table. The server asks the table when it gives one, on a node the plan comes before the account
ALTER TABLE users DROP CONSTRAINT IF EXISTS users_plan_check;
