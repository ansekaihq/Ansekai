-- A new server joins with a code the admin made for it, once. The key of the network only opens the releases from now on
CREATE TABLE network_invites (
    code_hash TEXT PRIMARY KEY,
    name TEXT NOT NULL DEFAULT '', -- Only this server may use it, empty lets any name
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL,
    used_at TIMESTAMPTZ,
    used_by TEXT
);

-- Keys of members the admin forgot: the name is free again, a certificate with the old key isn't
CREATE TABLE network_forgotten (
    member_key TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    forgotten_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- What a member that is out signed its use with, the months it was here stay on the bill
ALTER TABLE network_removed ADD COLUMN member_key TEXT NOT NULL DEFAULT '';

-- A member that signed its question for the keys once always has to
ALTER TABLE network_members ADD COLUMN signs_keys BOOLEAN NOT NULL DEFAULT false;

-- The login of ScyllaDB from the admin side, it counts before the one of the env file and the main hands it to its nodes
ALTER TABLE site_settings ADD COLUMN scylla_user TEXT NOT NULL DEFAULT '';
ALTER TABLE site_settings ADD COLUMN scylla_password TEXT NOT NULL DEFAULT '';
