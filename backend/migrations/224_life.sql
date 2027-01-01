-- Which life of this server it is: the second somebody brought it to this machine, out of a copy or by a move, 0 while it never left the one it was set up on.
-- Two machines may hold the same server after that, with the same name and the same keys. The one with the later life is the server, the other one stops
ALTER TABLE site_settings ADD COLUMN life BIGINT NOT NULL DEFAULT 0;
