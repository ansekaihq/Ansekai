-- Which pictures a version shows, so nobody has to read its text to know: a picture is thrown away when no version has it
ALTER TABLE mail_template_versions ADD COLUMN IF NOT EXISTS images UUID[] NOT NULL DEFAULT '{}';

CREATE INDEX IF NOT EXISTS mail_template_versions_game ON mail_template_versions (game_id);
CREATE INDEX IF NOT EXISTS mail_template_versions_created ON mail_template_versions (created_at);
-- Does a mail wait with a version
CREATE INDEX IF NOT EXISTS game_mails_template ON game_mails (template_id, template_version) WHERE state = 'waiting' AND template_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS mail_images_created ON mail_images (created_at);

-- Who said no to a template said it to this template, whatever it is called later, and to its name, whoever makes one of that name again
ALTER TABLE mail_refusals ADD COLUMN IF NOT EXISTS template_id UUID NOT NULL DEFAULT '00000000-0000-0000-0000-000000000000';
ALTER TABLE mail_refusals DROP CONSTRAINT IF EXISTS mail_refusals_pkey;
ALTER TABLE mail_refusals ADD PRIMARY KEY (player_id, kind, value, template_id);
CREATE INDEX IF NOT EXISTS mail_refusals_template ON mail_refusals (template_id);
