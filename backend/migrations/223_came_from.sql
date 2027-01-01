-- The short name in the link somebody came with, like `reddit` of /?from=reddit, only from letters a to z, digits and minus. It waits beside the code of a sign
-- up and beside a request, and stays with the account. The admin alone sees it
ALTER TABLE users ADD COLUMN came_from TEXT CHECK (came_from ~ '^[a-z0-9-]{1,32}$');
ALTER TABLE email_codes ADD COLUMN came_from TEXT CHECK (came_from ~ '^[a-z0-9-]{1,32}$');
ALTER TABLE pre_registrations ADD COLUMN came_from TEXT CHECK (came_from ~ '^[a-z0-9-]{1,32}$');
