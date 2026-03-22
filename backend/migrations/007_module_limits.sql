-- Rate limit rules and IP lists of a module
ALTER TABLE game_modules ADD COLUMN limits JSONB NOT NULL DEFAULT '{"rules":[],"allow":[],"block":[]}';
