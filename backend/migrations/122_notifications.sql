-- The Telegram of a developer, linked through the bot of the site with a code from the Account page
CREATE TABLE user_telegram (
    user_id UUID PRIMARY KEY REFERENCES users (id) ON DELETE CASCADE,
    chat_id TEXT NOT NULL UNIQUE,
    username TEXT NOT NULL DEFAULT '',
    linked_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- A code lives a few minutes and links one chat
CREATE TABLE telegram_codes (
    code TEXT PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    expires_at TIMESTAMPTZ NOT NULL
);

-- What a developer wants to hear of and where, the panel fills in the rest with defaults
ALTER TABLE users ADD COLUMN notifications JSONB NOT NULL DEFAULT '{}';

-- An event told once stays quiet until it clears, like a balance that went up again
CREATE TABLE notices_told (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    event TEXT NOT NULL,
    told_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (user_id, event)
);

-- What an account had used in its month, an hour apart, to see when it spends faster than it used to
CREATE TABLE spend_samples (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    at TIMESTAMPTZ NOT NULL DEFAULT now(),
    month TEXT NOT NULL,
    used_cents BIGINT NOT NULL,
    PRIMARY KEY (user_id, at)
);
