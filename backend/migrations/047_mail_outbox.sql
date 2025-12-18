-- Mails to accounts wait here until the mail server takes them, a restart loses none
CREATE TABLE mail_outbox (
    id BIGSERIAL PRIMARY KEY,
    to_address TEXT NOT NULL,
    template TEXT NOT NULL,
    language TEXT NOT NULL DEFAULT 'en',
    values JSONB NOT NULL DEFAULT '{}',
    attempts INTEGER NOT NULL DEFAULT 0,
    next_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    sent_at TIMESTAMPTZ,
    last_error TEXT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX mail_outbox_waiting ON mail_outbox (next_at) WHERE sent_at IS NULL;
