-- A server that joins again under its name after the admin forgot it counts from nothing. What is kept of its use says of which membership it is: when that one
-- began in milliseconds since 1970, 0 for one that is over and for the main itself. Rows from before this have none, the next look at them fills it in.
-- A main that goes back to the build before this writes seen_at alone, so joined only counts while joined_for is the same moment
ALTER TABLE overage_use ADD COLUMN IF NOT EXISTS joined BIGINT;
ALTER TABLE overage_use ADD COLUMN IF NOT EXISTS joined_for BIGINT;
