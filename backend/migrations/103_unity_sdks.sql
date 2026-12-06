-- The package for Unity and its WebGL builds are out: every game takes them until its owner turns them off on the SDK page
ALTER TABLE games ALTER COLUMN sdks SET DEFAULT '{web,godot,unity,unity-webgl}';
UPDATE games SET sdks = array_append(sdks, 'unity') WHERE NOT 'unity' = ANY(sdks);
UPDATE games SET sdks = array_append(sdks, 'unity-webgl') WHERE NOT 'unity-webgl' = ANY(sdks);
