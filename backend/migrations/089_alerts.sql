-- Where the alerts of the server go: the email of the admins, a Telegram chat, a Discord channel
ALTER TABLE site_settings ADD COLUMN alerts JSONB NOT NULL DEFAULT '{"email": true}';
