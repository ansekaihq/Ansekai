-- A subscription that ended after Paddle couldn't take its payment, the panel tells that apart from a plan that was canceled
ALTER TABLE billing_subscriptions ADD COLUMN was_past_due BOOLEAN NOT NULL DEFAULT false;
