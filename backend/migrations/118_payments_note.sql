-- What the checkout says while payments are off, the admin writes it; empty keeps the text of the panel
ALTER TABLE site_settings ADD COLUMN payments_note TEXT NOT NULL DEFAULT '';
