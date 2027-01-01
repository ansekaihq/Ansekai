-- The number of the office a charge was sent under. One that got no answer from Paddle before the main came back out of a copy isn't sent again by itself
ALTER TABLE overage_charges ADD COLUMN IF NOT EXISTS office BIGINT NOT NULL DEFAULT 1;

-- The charges of a subscription are looked up by its transactions
CREATE INDEX IF NOT EXISTS overage_charges_transaction ON overage_charges (transaction_id) WHERE transaction_id <> '';
