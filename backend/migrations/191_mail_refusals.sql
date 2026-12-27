-- What a player doesn't want any more: the mails of one template or everything a game sends from one address. Both are kept by their name and not by their id:
-- an address that is connected again and a template that is made again are the same thing for who said no. The codes a player asks for always go out
CREATE TABLE IF NOT EXISTS mail_refusals (
    player_id UUID NOT NULL REFERENCES players (id) ON DELETE CASCADE,
    game_id UUID NOT NULL,
    kind TEXT NOT NULL CHECK (kind IN ('address', 'template')),
    value TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (player_id, kind, value)
);

CREATE INDEX IF NOT EXISTS mail_refusals_game ON mail_refusals (game_id, kind, value);

-- What the links below the mails stand for. A link carries the key of its row and nothing else, locked with a key of this server: nobody can make one up, and a
-- copy of this table opens nothing. It speaks of the mailbox the mail went to. Who has an old mailbox of a player can't turn off the mails of the new one
CREATE TABLE IF NOT EXISTS mail_links (
    key TEXT PRIMARY KEY, -- 256 random bits
    game_id UUID NOT NULL,
    player_id UUID NOT NULL, -- No foreign key: the thread that sends mails writes this and would wait for whoever holds the row of the player
    email TEXT NOT NULL,
    template_id UUID NOT NULL,
    template_name TEXT NOT NULL, -- When the template is gone, else its name of today counts
    address TEXT NOT NULL,
    sent_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (player_id, email, template_id, address)
);

CREATE INDEX IF NOT EXISTS mail_links_game ON mail_links (game_id);
CREATE INDEX IF NOT EXISTS mail_links_sent ON mail_links (sent_at);
