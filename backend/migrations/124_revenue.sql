-- Every payment Paddle completed, what it was for and what it brought, for the revenue of the admin side
-- The amounts are in the currency Paddle pays out in when it told it, else in the one of the payment
CREATE TABLE billing_transactions (
    id TEXT PRIMARY KEY,
    environment TEXT NOT NULL,
    user_id UUID REFERENCES users (id) ON DELETE SET NULL,
    kind TEXT NOT NULL CHECK (kind IN ('plan', 'overage', 'balance', 'other')),
    currency TEXT NOT NULL DEFAULT '',
    subtotal_cents BIGINT NOT NULL DEFAULT 0, -- Before tax
    tax_cents BIGINT NOT NULL DEFAULT 0,
    fee_cents BIGINT NOT NULL DEFAULT 0,      -- What Paddle kept
    earnings_cents BIGINT NOT NULL DEFAULT 0, -- What is left for us
    completed_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX billing_transactions_when ON billing_transactions (environment, completed_at);
