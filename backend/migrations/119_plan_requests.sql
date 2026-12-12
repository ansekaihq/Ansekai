-- With the form on, an account asks the admin for a plan instead of buying it; the admin gives it as a gift or turns it away
ALTER TABLE site_settings ADD COLUMN plan_requests BOOLEAN NOT NULL DEFAULT false;

CREATE TABLE plan_requests (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    kind TEXT NOT NULL CHECK (kind IN ('individual', 'company')),
    name TEXT NOT NULL,
    company TEXT NOT NULL DEFAULT '', -- Only a company gives it
    plan TEXT NOT NULL,
    purpose TEXT NOT NULL,            -- What the plan is for
    message TEXT NOT NULL DEFAULT '',
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'approved', 'rejected')),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    decided_at TIMESTAMPTZ
);

-- One request of an account waits at a time, asking again changes it
CREATE UNIQUE INDEX plan_requests_waiting ON plan_requests (user_id) WHERE status = 'pending';
CREATE INDEX plan_requests_status ON plan_requests (status, created_at DESC);
