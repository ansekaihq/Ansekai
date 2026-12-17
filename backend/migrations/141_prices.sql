-- The prices of Paddle each environment sells, picked by the admin from the prices of Paddle: {"sandbox": {"sell": [...], "old": [...]}}
-- An environment without them sells the prices of the env file. Old ones are sold no more, a subscription on one keeps its plan
ALTER TABLE site_settings ADD COLUMN IF NOT EXISTS prices JSONB NOT NULL DEFAULT '{}';
