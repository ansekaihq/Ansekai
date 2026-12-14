-- A balance paid ahead: Solo games spend it on the regions above their plan
-- Every top-up is kept on its own, spending takes the oldest first, so what is left of each one is known if it is ever given back
CREATE TABLE balance_topups (
    id BIGSERIAL PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    environment TEXT NOT NULL,
    transaction_id TEXT NOT NULL UNIQUE,
    cents BIGINT NOT NULL CHECK (cents > 0),
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'paid')),
    -- What Paddle told when it was paid: the tax on top, its fee and what is left for us, in the currency of the payment
    currency TEXT NOT NULL DEFAULT '',
    tax_cents BIGINT NOT NULL DEFAULT 0,
    fee_cents BIGINT NOT NULL DEFAULT 0,
    earnings_cents BIGINT NOT NULL DEFAULT 0,
    refunded_cents BIGINT NOT NULL DEFAULT 0,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    paid_at TIMESTAMPTZ
);

CREATE INDEX balance_topups_user ON balance_topups (user_id, environment);

-- Every move of a balance, the balance is their sum: a top-up adds, use and refunds take away
CREATE TABLE balance_entries (
    id BIGSERIAL PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    environment TEXT NOT NULL,
    kind TEXT NOT NULL CHECK (kind IN ('topup', 'use', 'refund')),
    cents BIGINT NOT NULL,
    topup_id BIGINT REFERENCES balance_topups (id) ON DELETE SET NULL,
    -- What it came from, written once: the transaction of a top-up, the refunds of one, a month of use
    source TEXT NOT NULL UNIQUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX balance_entries_user ON balance_entries (user_id, environment);

-- How far under zero the developer lets the balance go before rooms of other regions close
ALTER TABLE users ADD COLUMN balance_floor_cents BIGINT NOT NULL DEFAULT 200 CHECK (balance_floor_cents BETWEEN 0 AND 2000);
