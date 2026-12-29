-- What a subscription really costs. Its plan gets other prices over time, a subscription keeps the one it began with: its card, and what the main expects to come in,
-- go by these. Written with everything Paddle tells of a subscription, one from before this is empty until Paddle was asked about it
ALTER TABLE billing_subscriptions ADD COLUMN price_id TEXT;
ALTER TABLE billing_subscriptions ADD COLUMN price_cents BIGINT;
ALTER TABLE billing_subscriptions ADD COLUMN currency TEXT;

-- The prices themselves stay in site_settings.prices, where 141 put them: {"sandbox": {"sell": [...], "old": [...], "imported": true}}. Each entry also keeps what
-- Paddle takes for it (cents, currency, trial). The list of the env file is read once into an environment without `imported` and never again
