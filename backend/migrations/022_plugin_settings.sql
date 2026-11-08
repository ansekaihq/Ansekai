-- A plugin can leave the settings of the Plugins module and keep its own, they live in game_modules under plugin:<id>
ALTER TABLE plugins ADD COLUMN own_settings BOOLEAN NOT NULL DEFAULT false;

CREATE FUNCTION drop_plugin_settings() RETURNS trigger AS $$
BEGIN
    DELETE FROM game_modules WHERE game_id = OLD.game_id AND module = 'plugin:' || OLD.id;
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER plugins_settings AFTER DELETE ON plugins FOR EACH ROW EXECUTE FUNCTION drop_plugin_settings();
