-- Paddle is the seller of the plans: it keeps the cards and the taxes, this server keeps which account pays for what

-- The customer of Paddle for an account, made the first time the account opens a checkout
CREATE TABLE billing_customers (
    user_id UUID PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
    customer_id TEXT NOT NULL UNIQUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- A subscription as the last event of Paddle told it, the plan of the account follows it
CREATE TABLE billing_subscriptions (
    id TEXT PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    customer_id TEXT NOT NULL,
    status TEXT NOT NULL,                -- active, trialing, past_due, paused or canceled
    plan TEXT NOT NULL,                  -- The plan of its price
    billing_interval TEXT NOT NULL,      -- month or year
    period_ends_at TIMESTAMPTZ,
    cancel_at TIMESTAMPTZ,               -- A cancel that Paddle has waiting for the end of the period
    paid_plan TEXT,                      -- A dearer plan that was paid for until paid_until, after a move to a cheaper one
    paid_until TIMESTAMPTZ,
    updated_at TIMESTAMPTZ NOT NULL      -- When Paddle changed it last, an older copy that comes late is left alone
);

CREATE INDEX billing_subscriptions_user ON billing_subscriptions (user_id);
CREATE INDEX billing_subscriptions_paid_until ON billing_subscriptions (paid_until) WHERE paid_until IS NOT NULL;

-- Every event of Paddle that was taken, it sends one again when it isn't sure the first arrived
CREATE TABLE billing_events (
    id TEXT PRIMARY KEY,
    type TEXT NOT NULL,
    occurred_at TIMESTAMPTZ NOT NULL,
    received_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- The use above the plan of a month, charged once on the subscription
CREATE TABLE usage_charges (
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    month DATE NOT NULL,
    plan TEXT NOT NULL,
    cents BIGINT NOT NULL,               -- The use of the month with what a month too small to charge left over
    status TEXT NOT NULL,                -- charged, carried, waiting, failed or uncollectible
    attempts INT NOT NULL DEFAULT 0,
    subscription_id TEXT,
    detail TEXT NOT NULL DEFAULT '',
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (user_id, month)
);
