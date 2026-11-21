-- Every sign in, every sign up and a new password wait for a code sent to the email
-- The browser keeps the ticket, only its hash and the hash of the code are here
CREATE TABLE email_codes (
    ticket_hash TEXT PRIMARY KEY,
    purpose TEXT NOT NULL CHECK (purpose IN ('sign_in', 'sign_up', 'reset')),
    email TEXT NOT NULL,
    user_id UUID REFERENCES users(id) ON DELETE CASCADE, -- A sign in and a new password are for an account
    display_name TEXT,
    password_hash TEXT, -- A sign up keeps its password here until its code comes
    code_hash TEXT NOT NULL,
    attempts INT NOT NULL DEFAULT 0,
    expires_at TIMESTAMPTZ NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- How many codes an email got lately
CREATE INDEX email_codes_email ON email_codes (email, created_at);
