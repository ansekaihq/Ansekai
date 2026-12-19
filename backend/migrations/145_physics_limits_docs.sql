-- A 2D world holds a few sensors, Box2D finds their overlaps outside the limit of pairs; vectors and options are plain tables, no __index runs
UPDATE docs SET body = replace(body,
    $text$- A machine has 4 worlds at most, 2D and 3D together. A world has room for 4096 bodies at most.$text$,
    $text$- A machine has 4 worlds at most, 2D and 3D together. A world has room for 4096 bodies at most.
- A 2D world has 65536 divided by its `maxBodies` sensors, 4 at least: 64 in a world of the usual 1024 bodies, 16 in one of 4096. Box2D checks every sensor against every body, a world that needs more sensors asks for fewer bodies. A removed sensor gives its place back.
- Vectors and options are read as plain tables: a field a metatable would give through `__index` isn't seen, no code runs in the middle of a call.$text$)
WHERE slug = 'physics';
