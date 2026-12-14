-- A region that missed a minute or two is counted down on the status but opened no incident: now every one opens, hidden while it is short.
-- The admin sees them all and shows or hides any of them
ALTER TABLE incidents ADD COLUMN hidden BOOLEAN NOT NULL DEFAULT false;
