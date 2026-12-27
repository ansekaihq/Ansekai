-- How the mails with codes look, each of them designed like a template. Their words are of this server and stand in no row. A game without a row here has the
-- color and the logo it picked in mail_looks
CREATE TABLE IF NOT EXISTS mail_code_designs (
    game_id UUID NOT NULL REFERENCES games (id) ON DELETE CASCADE,
    kind TEXT NOT NULL CHECK (kind IN ('reset', 'verify', 'change')),
    content JSONB NOT NULL,
    images UUID[] NOT NULL DEFAULT '{}',
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (game_id, kind)
);

-- A template has its texts in many languages from here on, inside of its content. What was saved before stays as it is, the server reads both. The language a
-- mail goes out in stands in game_mails.locale, it was there already for the codes
