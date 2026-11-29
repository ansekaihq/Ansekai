-- Handlers of a room in another region take turns on Player Data, the home sends changes of the Cache and of Player Data too
UPDATE docs SET body = replace(body, $old$| Reads of the Realtime Database | Answer from a copy, the home sends every change of a path the room reads |$old$, $new$| Reads of the Realtime Database, the Cache and Player Data of other players | Answer from a copy, the home sends every change of what the room reads |$new$),
    updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body, $old$A handler that waited goes on after other ticks ran, they may have changed what it read before. To count, use `increment` or a write with a version rather than a read and a write.$old$, $new$A handler that waited goes on after other ticks ran. On Player Data they take turns: while a handler waits for Player Data, the others reach Player Data only after it ended, so a read and a write of a handler can't miss what another one wrote. Other data has no turns, they may have changed what a handler read before it waited: to count in the Realtime Database or the Cache, use `cache.increment` or a write with a version rather than a read and a write.$new$),
    updated_at = now()
WHERE slug = 'rooms';
