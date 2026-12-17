-- Every plan an account had and since when: use above a plan is charged against the plan of its month, not the one the account has now
CREATE TABLE IF NOT EXISTS plan_history (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    plan TEXT NOT NULL,
    since TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS plan_history_user ON plan_history (user_id, since);

-- Accounts from before know only the plan they have, it counts from the day they were made
INSERT INTO plan_history (user_id, plan, since)
SELECT id, plan, created_at FROM users u WHERE NOT EXISTS (SELECT 1 FROM plan_history h WHERE h.user_id = u.id);

-- The database writes it itself, every way a plan changes goes through it
CREATE OR REPLACE FUNCTION keep_plan_history() RETURNS trigger AS $$
BEGIN
    IF TG_OP = 'INSERT' OR NEW.plan IS DISTINCT FROM OLD.plan THEN
        INSERT INTO plan_history (user_id, plan, since) VALUES (NEW.id, NEW.plan, now());
    END IF;

    RETURN NEW;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS users_plan_history ON users;
CREATE TRIGGER users_plan_history AFTER INSERT OR UPDATE OF plan ON users FOR EACH ROW EXECUTE FUNCTION keep_plan_history();

-- A charge whose answer never came: Paddle has no idempotency keys, so it isn't sent again before the transactions of Paddle show it didn't happen
ALTER TABLE overage_charges DROP CONSTRAINT IF EXISTS overage_charges_status_check;
ALTER TABLE overage_charges ADD CONSTRAINT overage_charges_status_check CHECK (status IN ('waiting', 'charged', 'failed', 'uncollectible', 'unsure'));
ALTER TABLE overage_charges ADD COLUMN IF NOT EXISTS sent_at TIMESTAMPTZ;
