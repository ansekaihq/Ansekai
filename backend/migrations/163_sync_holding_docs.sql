-- What the audit of the sync changed: the code wins over a player that holds a ball, a held ball falls and can't stay glued up in the air, a door
-- waits for the lowest round trip of a player, a deploy key reads the reports without emails

UPDATE docs SET body = replace(body, $old$A second after the last touch, or when another player takes it while it is slow, the server moves it again from where it was accepted, with its speed.$old$,
  $new$A second after the last touch, or when another player takes it while it is slow, the server moves it again from where it was accepted, with its speed.

A held ball still falls: between two touches nothing but the level holds it up, so one that stays higher than a ball thrown at the last touch would, with nothing under it, is taken back as **float**. One a player holds up in the air with nothing under it, like a ball glued to its body, goes back to the server after 2 seconds and that player can't take it for a second; on the floor a player dribbles as long as it likes. When the code of the room moves an object a player holds, with `setPosition`, `setRotation`, `setVelocity` or `addImpulse`, the player lets go at once and the code wins: a ball put back in the middle after a goal stays there. `sync.authority` goes to the players that see the object and to the one that let it go.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$A kinematic object of the world, like a door, is a wall once it stood still for the round trip of the player and 200 ms more: the player saw it a little in the past.$old$,
  $new$A kinematic object of the world, like a door, is a wall once it stood still for the lowest round trip the player had in the room, 300 ms at most, and 200 ms more: the player saw it a little in the past, and a ping made high on purpose buys no time.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$  -- report.kind is "wall", "inside", "speed" or "teleport", report.by is in meters$old$,
  $new$  -- report.kind is "wall", "inside", "speed", "teleport" or "float", report.by is in meters$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$a teleport 0.5, a wall 0.35, inside 0.25 and speed 0.05 to 0.2 by how far past it went.$old$,
  $new$a teleport 0.5, a wall 0.35, inside or a floating ball 0.25 and speed 0.05 to 0.2 by how far past it went.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$A deploy key that reads gets them from `GET /api/game/rooms/cheats?id=<game id>`.$old$,
  $new$A deploy key that reads gets them from `GET /api/game/rooms/cheats?id=<game id>`, with the ids of the players and not their emails.$new$)
WHERE slug = 'sync';

UPDATE docs SET body = replace(body, $old$| `object:setPosition(v)`, `object:setRotation(v)`, `object:setVelocity(v)` | Puts it somewhere at once, sets its speed |$old$,
  $new$| `object:setPosition(v)`, `object:setRotation(v)`, `object:setVelocity(v)` | Puts it somewhere at once, sets its speed; a player that holds it lets go first |$new$)
WHERE slug = 'worlds';
