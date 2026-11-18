-- Kumi checks shots with lag compensation, and a value that changes inside an if needs a variable, the page of Kumi says both
UPDATE docs SET body = replace(body, $old$| The API | Every function of [Player Data](player-data), the [Realtime Database](realtime-database), [Files](files), the [Cache](cache), [rooms](rooms) and [physics](physics) is a node |$old$, $new$| The API | Every function of [Player Data](player-data), the [Realtime Database](realtime-database), [Files](files), the [Cache](cache), [rooms](rooms), [physics](physics) and [lag compensation](lag-compensation) is a node |$new$),
    updated_at = now()
WHERE slug = 'kumi';

UPDATE docs SET body = replace(body, $old$On tick  → Step (world, seconds)
```$old$, $new$On tick  → Step (world, seconds)
```

A wire carries one value. A value that changes inside a Branch or a loop and is read after it, like the damage of a shot that is bigger for a head, lives in a variable: **Set damage** on both sides, **Get damage** after them. Code → Kumi says so when a local of the code changes like that.$new$),
    updated_at = now()
WHERE slug = 'kumi';
