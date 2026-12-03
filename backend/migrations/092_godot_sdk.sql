-- The Godot plugin is out: every game takes it until its owner turns it off on the SDK page
ALTER TABLE games ALTER COLUMN sdks SET DEFAULT '{web,godot}';
UPDATE games SET sdks = array_append(sdks, 'godot') WHERE NOT 'godot' = ANY(sdks);
