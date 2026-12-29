-- What the admin gives the people of a game jam: a plan for some months, or balance. The server hands it out by itself, a page of people at a time
CREATE TABLE jam_gifts (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    jam_id UUID NOT NULL REFERENCES jams (id) ON DELETE CASCADE,
    plan TEXT NOT NULL DEFAULT '',     -- Empty for balance
    months INT NOT NULL DEFAULT 0,
    cents BIGINT NOT NULL DEFAULT 0,
    audience TEXT NOT NULL CHECK (audience IN ('all', 'game', 'one')), -- Everybody in the jam, those with a game in it, or one person
    user_id UUID REFERENCES users (id) ON DELETE CASCADE,
    at_end BOOLEAN NOT NULL DEFAULT false, -- It waits for the end of the jam, and moves with it
    given_by UUID REFERENCES users (id) ON DELETE SET NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    begun_at TIMESTAMPTZ,              -- From here on it can't be cancelled, and who joins later isn't part of it
    done_at TIMESTAMPTZ,
    cancelled_at TIMESTAMPTZ,
    CHECK ((plan <> '' AND months > 0 AND cents = 0) OR (plan = '' AND months = 0 AND cents > 0)),
    CHECK ((audience = 'one') = (user_id IS NOT NULL))
);

CREATE INDEX jam_gifts_jam ON jam_gifts (jam_id, created_at);
CREATE INDEX jam_gifts_open ON jam_gifts (created_at) WHERE done_at IS NULL AND cancelled_at IS NULL;

-- What became of a gift for each person, once for both
CREATE TABLE jam_gift_people (
    gift_id UUID NOT NULL REFERENCES jam_gifts (id) ON DELETE CASCADE,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    outcome TEXT NOT NULL CHECK (outcome IN ('given', 'not_above', 'banned', 'failed')), -- Not above the plan the account has, so it got nothing
    tries INT NOT NULL DEFAULT 1,      -- Of one that failed, it is tried a few times
    at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (gift_id, user_id)
);

CREATE INDEX jam_gift_people_user ON jam_gift_people (user_id);

-- What a plan was given for: the gift of a jam and the account. A server that stopped in the middle finds here that it is given already
ALTER TABLE plan_gifts ADD COLUMN source TEXT UNIQUE;

-- Balance that nobody paid for. It has no top-up, so it is no revenue and nothing of it can go back to a card
ALTER TABLE balance_entries DROP CONSTRAINT balance_entries_kind_check;
ALTER TABLE balance_entries ADD CONSTRAINT balance_entries_kind_check CHECK (kind IN ('topup', 'use', 'refund', 'gift'));

-- jams.let_in stays and nobody reads it any more: an account that is made with the code of a jam has its place at once, so the places alone say how many
-- come in
