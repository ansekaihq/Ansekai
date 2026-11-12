-- Every change of an account that its homes must hear raises its revision: a new plan or a hold, docs/cluster.md
ALTER TABLE users ADD COLUMN account_revision BIGINT NOT NULL DEFAULT 1;

-- On the main: the revision every home of an account last took, a home that was down gets the rest when it is back
CREATE TABLE account_deliveries (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    home TEXT NOT NULL,
    revision BIGINT NOT NULL,
    PRIMARY KEY (user_id, home)
);
