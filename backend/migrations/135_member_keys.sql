-- Every member signs what it says with a key of its own, the main signs the public half into its certificate
-- One member that is broken into can't speak for another one anymore, the key of gossip only keeps strangers out
ALTER TABLE site_settings ADD COLUMN IF NOT EXISTS member_private text NOT NULL DEFAULT '';
ALTER TABLE site_settings ADD COLUMN IF NOT EXISTS member_public text NOT NULL DEFAULT '';

-- On the main, the public key every member proved it holds, the certificates are signed with it
ALTER TABLE network_members ADD COLUMN IF NOT EXISTS member_key text NOT NULL DEFAULT '';
