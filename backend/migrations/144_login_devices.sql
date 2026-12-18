-- Browsers that signed in to an account. Fifty wrong passwords of strangers make the account wait, its owner's own browser goes on:
-- the cookie only lets a sign in try, the password and the code are asked the same
CREATE TABLE IF NOT EXISTS login_devices (
    token_hash TEXT PRIMARY KEY,
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS login_devices_user_id ON login_devices (user_id, created_at);
