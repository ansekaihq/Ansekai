-- The admin turns payments off and on, in the sandbox and in production alike: off, nothing is sold and Paddle isn't heard
ALTER TABLE site_settings ADD COLUMN payments_enabled BOOLEAN NOT NULL DEFAULT TRUE;
