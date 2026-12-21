-- The Unity page installs the package of 1.4.0, with the objects of the world a player holds and synced objects in WebGL
UPDATE docs SET body = replace(body, '#upm/v1.3.0', '#upm/v1.4.0') WHERE slug = 'unity-sdk';
