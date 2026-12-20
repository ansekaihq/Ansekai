-- The Unity page installs the package of 1.3.0, the first with worlds and synced objects
UPDATE docs SET body = replace(body, '#upm/v1.1.0', '#upm/v1.3.0') WHERE slug = 'unity-sdk';
