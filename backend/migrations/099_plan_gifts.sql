-- A plan the admin gave an account for a number of months without payment, it ends by itself, then the account goes back to what it pays for
CREATE TABLE plan_gifts (
    id BIGSERIAL PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    plan TEXT NOT NULL,
    starts_at TIMESTAMPTZ NOT NULL,
    ends_at TIMESTAMPTZ NOT NULL,
    given_by UUID REFERENCES users(id) ON DELETE SET NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    ended BOOLEAN NOT NULL DEFAULT false -- The account was settled after the gift ran out
);

CREATE INDEX plan_gifts_user ON plan_gifts (user_id);
CREATE INDEX plan_gifts_running ON plan_gifts (ends_at) WHERE NOT ended;
