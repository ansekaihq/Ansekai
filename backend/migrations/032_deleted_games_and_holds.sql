-- A deleted game keeps its record and its bills for good, its players, data and files go after 60 days, docs/cluster.md
ALTER TABLE games ADD COLUMN deleted_at TIMESTAMPTZ;
ALTER TABLE games ADD COLUMN purged_at TIMESTAMPTZ;
ALTER TABLE games ADD COLUMN home_stopped BOOLEAN NOT NULL DEFAULT true; -- On the main: false until the home of a deleted game heard of it

-- The name of a deleted game is free again
DROP INDEX games_owner_name;
CREATE UNIQUE INDEX games_owner_name ON games (owner_id, lower(name)) WHERE deleted_at IS NULL;
CREATE INDEX games_deleted ON games (deleted_at) WHERE deleted_at IS NOT NULL AND purged_at IS NULL;

-- The admin can hold an account for a while or for good, its games stop and nothing of it is deleted
ALTER TABLE users ADD COLUMN status TEXT NOT NULL DEFAULT 'active' CHECK (status IN ('active', 'suspended', 'banned'));
ALTER TABLE users ADD COLUMN status_until TIMESTAMPTZ; -- Empty while held means for good, a hold that passed counts as active
ALTER TABLE users ADD COLUMN status_reason TEXT NOT NULL DEFAULT '';
