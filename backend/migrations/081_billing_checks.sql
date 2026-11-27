-- When a subscription began and its period began, and when this server last asked Paddle about it itself
ALTER TABLE billing_subscriptions ADD COLUMN started_at TIMESTAMPTZ;
ALTER TABLE billing_subscriptions ADD COLUMN period_starts_at TIMESTAMPTZ;
ALTER TABLE billing_subscriptions ADD COLUMN checked_at TIMESTAMPTZ;

-- Notifications of Paddle that never reached this server and were sent again, a few tries each so a broken webhook isn't hidden
CREATE TABLE billing_replays (
    notification_id TEXT PRIMARY KEY,
    event_id TEXT NOT NULL DEFAULT '',
    attempts INT NOT NULL DEFAULT 0,
    replayed_at TIMESTAMPTZ NOT NULL DEFAULT now()
);
