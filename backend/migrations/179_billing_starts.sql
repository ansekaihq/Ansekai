-- Use only has a price while payments run. Turning them on, off or to the other environment of Paddle begins and ends a span. It starts once every account was
-- measured: started_at is empty until then and 0 for payments that ran before this was kept. Times of servers are in milliseconds since 1970
CREATE TABLE IF NOT EXISTS billing_spans (
    id BIGSERIAL PRIMARY KEY,
    environment TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    started_at BIGINT,
    measured_at BIGINT, -- When the numbers of every server were in last
    ended_at TIMESTAMPTZ
);

CREATE UNIQUE INDEX IF NOT EXISTS billing_spans_running ON billing_spans ((ended_at IS NULL)) WHERE ended_at IS NULL;

-- What each server counted for an account in a month as it was seen last, and how much of that has a price in each environment. The server of the main is the
-- empty name
CREATE TABLE IF NOT EXISTS overage_use (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    month TEXT NOT NULL,
    server TEXT NOT NULL,
    seen JSONB NOT NULL,
    seen_at BIGINT NOT NULL,
    counted JSONB NOT NULL DEFAULT '{}',
    PRIMARY KEY (user_id, month, server)
);

-- Until when each server told everything it counted
CREATE TABLE IF NOT EXISTS billing_servers (
    server TEXT PRIMARY KEY,
    told_at BIGINT NOT NULL
);

UPDATE docs SET body = body || $new$

## While payments are off

A server can run without payments, for a time or for good. What you use then is free: it is never charged later, not to a card and not to your balance. When payments are turned on, the use of the month counts from there and the plan starts with all it includes. A month of Solo is only ever paid from the balance.
$new$, updated_at = now()
WHERE slug = 'plans-and-billing' AND body NOT LIKE '%## While payments are off%';
