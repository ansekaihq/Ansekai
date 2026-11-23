-- Lag compensation for 2D games: circles and rects, raycast2d and overlap2d leave z out
UPDATE docs SET body = replace(body, $old$| Box | `box` is the center, `size` is the full size |$old$, $new$| Box | `box` is the center, `size` is the full size |
| Circle | `circle` is the center, `radius`, for 2D games |
| Rect | `rect` is the center, `size` is its width and height, for 2D games |$new$), updated_at = now() WHERE slug = 'lag-compensation';

UPDATE docs SET body = replace(body, $old$| `history.overlap(at, center, radius, options)` | Every part a sphere touches, a list of `id` and `part`, for melee and explosions |$old$, $new$| `history.overlap(at, center, radius, options)` | Every part a sphere touches, a list of `id` and `part`, for melee and explosions |
| `history.raycast2d(...)`, `history.overlap2d(...)` | The same two on the plane of x and y for 2D games, see below |$new$), updated_at = now() WHERE slug = 'lag-compensation';

UPDATE docs SET body = replace(body, $old$## A player can't look too far back$old$, $new$## 2D games

A game on a plane records circles and rects and asks with `raycast2d` and `overlap2d`. They take the same arguments as `raycast` and `overlap`, and a point can be a vector or a table with `x` and `y`. z is left out everywhere: of the ray and of every part, a sphere counts as a circle, a capsule lies on the plane and a box is a rect. A body whose z drifted is still hit.

```lua
ansekai.history.record(id, {
  body = { circle = vector.create(x, y), radius = 0.5 },
  shield = { rect = vector.create(x + 0.6, y), size = vector.create(0.2, 1.2) },
})

local hit = ansekai.history.raycast2d(message.at, origin, direction, 50, { player = player })
```

`history.at` gives circles and rects back the way they were written. Kumi has the node **Raycast back 2D**.

## A player can't look too far back$new$), updated_at = now() WHERE slug = 'lag-compensation';
