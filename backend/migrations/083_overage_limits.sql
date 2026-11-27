-- Use above the plan is only allowed up to what the developer sets: for the account and for each game, nothing by default
ALTER TABLE users ADD COLUMN overage_limit_cents BIGINT NOT NULL DEFAULT 0 CHECK (overage_limit_cents >= 0);
ALTER TABLE games ADD COLUMN overage_limit_cents BIGINT NOT NULL DEFAULT 0 CHECK (overage_limit_cents >= 0);

-- What the main tells every server of the network about an account: the credit of its plan and the limits that apply now
ALTER TABLE users ADD COLUMN spend_rules JSONB NOT NULL DEFAULT '{}';

-- Use above the plan is charged every week, a charge names how much of it belongs to each month
CREATE TABLE overage_charges (
    id BIGSERIAL PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    environment TEXT NOT NULL,
    months JSONB NOT NULL,
    cents BIGINT NOT NULL CHECK (cents > 0),
    reason TEXT NOT NULL CHECK (reason IN ('week', 'cancel', 'end')),
    status TEXT NOT NULL DEFAULT 'waiting' CHECK (status IN ('waiting', 'charged', 'failed', 'uncollectible')),
    attempts INT NOT NULL DEFAULT 0,
    subscription_id TEXT NOT NULL DEFAULT '',
    detail TEXT NOT NULL DEFAULT '',
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX overage_charges_user ON overage_charges (user_id, created_at DESC);
CREATE INDEX overage_charges_open ON overage_charges (status) WHERE status IN ('waiting', 'failed');

-- When the use of an account is next looked at for a charge
CREATE TABLE overage_weeks (
    user_id UUID PRIMARY KEY REFERENCES users (id) ON DELETE CASCADE,
    next_at TIMESTAMPTZ NOT NULL
);

-- A limit that was reached is told to the developer once a month
CREATE TABLE overage_notices (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    game_id TEXT NOT NULL, -- Empty for the limit of the account
    month DATE NOT NULL,
    PRIMARY KEY (user_id, game_id, month)
);
