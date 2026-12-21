-- The code of a room reads where the synced objects are: the page of synced objects tells how, Kumi has it as a node

UPDATE docs SET body = replace(body, $old$## What the room checks
$old$, $new$## In the code of the room

`ansekai.room.sync.position(player)` is where the first synced object of a player is, as the room last accepted it, `nil` while it has none; Kumi has it as **Synced position**. `ansekai.room.sync.objects(player)` lists the objects of a player, or of everyone without one, each with `id`, `owner` (none for an object of the world), `prefab`, `key`, `position`, `rotation` in radians around x, y and z and `velocity`.

A place read this way passed the checks of the room, so a pickup or a goal counted on it can't be won with a move through a wall:

```lua
ansekai.tick(function(ctx, seconds)
  for _, player in ipairs(ansekai.room.players()) do
    local at = ansekai.room.sync.position(player)

    if at ~= nil and vector.magnitude(at - goal) < 1.5 then
      ansekai.room.broadcast({ kind = "scored", by = player })
    end
  end
end)
```

## What the room checks
$new$)
WHERE slug = 'sync';
