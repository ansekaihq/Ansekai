-- The admin turns the free trial of each paid plan on or off, a plan it never named keeps the trial its price has in Paddle
ALTER TABLE site_settings ADD COLUMN IF NOT EXISTS trials JSONB NOT NULL DEFAULT '{}';
