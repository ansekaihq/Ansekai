-- A mail keeps the id of its account when that one goes. To take the id out of a month of mails held everybody up who waited for one of them
ALTER TABLE game_mails DROP CONSTRAINT IF EXISTS game_mails_account_id_fkey;
DROP INDEX IF EXISTS game_mails_account;
