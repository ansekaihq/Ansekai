-- What an account used on one server, signed by that server: the bill counts on rows other servers write, so each one proves who wrote it
-- The kind is a month like 2026-12, or saves for what the account keeps there. The body is JSON, the signature covers the account, the kind and the server too
CREATE TABLE IF NOT EXISTS signed_usage (
    account uuid,
    kind text,
    node text,
    body text,
    signature text,
    PRIMARY KEY ((account, kind), node)
);
