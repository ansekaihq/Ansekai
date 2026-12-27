-- Mails that are done stay when their address is taken out and connected again: the key of a mail that went out and the ten a day of a player count on
ALTER TABLE game_mails ALTER COLUMN account_id DROP NOT NULL;
ALTER TABLE game_mails DROP CONSTRAINT IF EXISTS game_mails_account_id_fkey;
ALTER TABLE game_mails ADD CONSTRAINT game_mails_account_id_fkey FOREIGN KEY (account_id) REFERENCES game_mail_accounts (id) ON DELETE SET NULL;

-- An account that goes finds its mails, a test is found without a look at all the others, and what is old without a look at what has to stay
CREATE INDEX IF NOT EXISTS game_mails_account ON game_mails (account_id);
CREATE INDEX IF NOT EXISTS game_mails_tests ON game_mails (account_id) WHERE state = 'waiting' AND type = 'test';
CREATE INDEX IF NOT EXISTS game_mails_old ON game_mails (created_at) WHERE dedupe_key IS NULL AND state <> 'waiting';

-- Texts the server refused hold back what code sends and never the codes of players
ALTER TABLE game_mail_accounts ADD COLUMN IF NOT EXISTS texts_rest_until TIMESTAMPTZ;

-- The names a template had. One that is made with such a name again is the same thing for who said no to it
CREATE TABLE IF NOT EXISTS mail_template_names (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    template_id UUID NOT NULL,
    used_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, name, template_id)
);

CREATE INDEX IF NOT EXISTS mail_template_names_template ON mail_template_names (template_id, used_at);
INSERT INTO mail_template_names (game_id, name, template_id) SELECT game_id, name, id FROM mail_templates ON CONFLICT DO NOTHING;
