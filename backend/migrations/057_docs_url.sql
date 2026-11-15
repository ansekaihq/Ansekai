-- Where the docs of this site live, the landing links there when the admin filled it in
ALTER TABLE site_settings ADD COLUMN docs_url TEXT NOT NULL DEFAULT '';
