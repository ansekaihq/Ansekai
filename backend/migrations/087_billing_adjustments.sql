-- A charge of use above the plan is one transaction of Paddle, its refunds and chargebacks come later as adjustments
ALTER TABLE overage_charges ADD COLUMN transaction_id TEXT NOT NULL DEFAULT '';
ALTER TABLE overage_charges ADD COLUMN refunded_cents BIGINT NOT NULL DEFAULT 0;

-- Every refund, credit and chargeback Paddle tells, of plans and of use alike, as Paddle last sent it
CREATE TABLE billing_adjustments (
    id TEXT PRIMARY KEY,
    environment TEXT NOT NULL,
    transaction_id TEXT NOT NULL,
    subscription_id TEXT NOT NULL DEFAULT '',
    user_id UUID REFERENCES users (id) ON DELETE SET NULL,
    action TEXT NOT NULL,   -- refund, credit, chargeback, chargeback_reverse and the others of Paddle
    status TEXT NOT NULL,   -- pending_approval, approved, rejected, reversed
    cents BIGINT NOT NULL DEFAULT 0, -- Before tax, like the charges
    currency TEXT NOT NULL DEFAULT '',
    reason TEXT NOT NULL DEFAULT '',
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL
);

CREATE INDEX billing_adjustments_transaction ON billing_adjustments (transaction_id);
