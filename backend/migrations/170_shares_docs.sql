-- What one plugin offers, how long its calls wait, and the time the loops and rooms of a game have on the server
UPDATE docs SET body = replace(body, $old$A game has up to 50 plugins, a plugin is up to 64 KB of code.$old$,
  $new$A game has up to 50 plugins, a plugin is up to 64 KB of code and has up to 256 rpcs and 64 timers.

A run takes 100 ms of code time and 5 seconds with its waits. A call that waits more than a second for data another run holds, or 3 seconds for the database, ends the run and undoes it, the log says so. Slow runs of a game wait behind each other, not in front of other games.$new$), updated_at = now()
WHERE slug = 'plugins';

UPDATE docs SET body = replace(body, $old$A game has up to 50 loops, the plan says how many run at once.$old$,
  $new$A game has up to 50 loops, the plan says how many run at once. Waits for the database don't count as code time, but all loops of a game wait at most ten times their code time in a second, half a second at least; ticks above it are skipped.$new$), updated_at = now()
WHERE slug = 'loops';

UPDATE docs SET body = replace(body, $old$Publishing keeps a version, new rooms take the live version and open rooms finish with the code they started with.$old$,
  $new$All rooms of a game share the time their steps take on a server, their waits for data too: half a second in every second with Solo, 2 seconds with Studio and 4 with Live, several rooms run at once. Rooms that take more tick late and the log says so. A room of 128 ticks with a thread of its own doesn't count.

Publishing keeps a version, new rooms take the live version and open rooms finish with the code they started with.$new$), updated_at = now()
WHERE slug = 'rooms';
