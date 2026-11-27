-- Paddle has a sandbox to try and production to sell, the admin picks one on the admin side; empty means the one of the env file
ALTER TABLE site_settings ADD COLUMN paddle_environment TEXT NOT NULL DEFAULT '' CHECK (paddle_environment IN ('', 'sandbox', 'production'));

-- A customer and a subscription belong to one environment, one of the sandbox never gives a plan while production runs
-- Rows from before are given the environment of the env file when the server starts
ALTER TABLE billing_customers ADD COLUMN environment TEXT NOT NULL DEFAULT '';
ALTER TABLE billing_customers DROP CONSTRAINT billing_customers_pkey;
ALTER TABLE billing_customers ADD PRIMARY KEY (user_id, environment);
ALTER TABLE billing_subscriptions ADD COLUMN environment TEXT NOT NULL DEFAULT '';
