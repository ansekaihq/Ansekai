-- A trial that began while the admin had the trial of its plan turned off. It is ended, also when Paddle or this server was away at first. Decided once, when the
-- subscription is first kept: who has a trial already keeps it when the trial of the plan is turned off later
ALTER TABLE billing_subscriptions ADD COLUMN trial_refused BOOLEAN NOT NULL DEFAULT false;
