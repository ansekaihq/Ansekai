-- What games purged before this left behind: their content still counted in the cloud saves of the account, their deploy keys were still there
DELETE FROM content_versions c USING games g WHERE g.id = c.game_id AND g.purged_at IS NOT NULL;
DELETE FROM content_texts c USING games g WHERE g.id = c.game_id AND g.purged_at IS NOT NULL;
DELETE FROM content_config c USING games g WHERE g.id = c.game_id AND g.purged_at IS NOT NULL;
DELETE FROM content_settings c USING games g WHERE g.id = c.game_id AND g.purged_at IS NOT NULL;
DELETE FROM deploy_keys k USING games g WHERE g.id = k.game_id AND g.purged_at IS NOT NULL;
DELETE FROM data_leases l USING games g WHERE g.id::text = l.game_id::text AND g.purged_at IS NOT NULL;
