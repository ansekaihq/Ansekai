-- What a key of the cache takes, uploads that hardly move, writes for players who are gone, and code that ends with its time
UPDATE docs SET body = replace(body,
$old$A full cache drops the oldest keys first, then answers `cache_full`.$old$,
$new$A full cache drops the oldest keys first, then answers `cache_full`. A key counts with all it takes in memory: about 0.4 KB, its name and its value. A key on disk is in memory too, with its name and about 0.6 KB. A player has 1000 keys in a game, a new one above that takes the place of its oldest.$new$), updated_at = now()
WHERE slug = 'cache';

UPDATE docs SET body = replace(body,
$old$When the parts of every account together are more than the server has, a write can be refused with `cache_full`.$old$,
$new$When the parts of every account together are more than the server has, every part is smaller by as much and the admins hear of it. A key on disk keeps its name in memory, that counts here too.$new$), updated_at = now()
WHERE slug = 'cluster';

UPDATE docs SET body = replace(replace(body,
$old$They go earlier when the disk gets short, and 2 GB of them wait for one game at most |$old$,
$new$They go earlier when the disk gets short, the biggest first, and 2 GB or 10,000 of them wait for one game at most |$new$),
$old$Megabytes of memory that the caches of every game share |$old$,
$new$Megabytes of memory that the caches of every game share. The admins get an alert when the plans of the accounts here give more than this and it runs out |$new$), updated_at = now()
WHERE slug = 'configuration';

UPDATE docs SET body = replace(body,
$old$and it ends within 12 hours (`upload_too_slow`).$old$,
$new$and after its first five minutes it has to bring at least 16 KB a second. A slower one, or one that takes longer than 12 hours, gets `upload_too_slow`.$new$), updated_at = now()
WHERE slug = 'files';

UPDATE docs SET body = replace(replace(replace(body,
$old$| `upload_too_slow` | The upload took longer than 12 hours |$old$,
$new$| `upload_too_slow` | The upload brought less than 16 KB a second after five minutes, or took longer than 12 hours |$new$),
$old$| `key_not_found` | The key isn't there |$old$,
$new$| `key_not_found` | The key isn't there |
| `player_not_found` | The game has no such player, or it was deleted a moment ago |$new$),
$old$| `timeout`, `network_error` | The server didn't answer, the SDK tells these apart |$old$,
$new$| `database_unavailable` | The database is away or took too long for this call, try again |
| `timeout`, `network_error` | The server didn't answer, the SDK tells these apart |
| `connection_lost` | The call left and its connection broke before the answer came. The server may have run it, so read before you write again |$new$), updated_at = now()
WHERE slug = 'errors';

UPDATE docs SET body = replace(body,
$old$`version: 0` only creates a key that isn't there.$old$,
$new$`version: 0` only creates a key that isn't there. A write for a player who was deleted gets `player_not_found`, in server code too.$new$), updated_at = now()
WHERE slug = 'player-data';

UPDATE docs SET body = replace(body,
$old$A loop or a room that fails five times in a row stops.$old$,
$new$A loop or a room that fails five times in a row stops.

Functions of the library like `string.find` and `table.sort` end with the time of the code too, and so does a big value the code gives back. When the server itself ends twice in a day while the same code runs, that code doesn't run again until it changes or the server gets a new version, and the log says so.$new$), updated_at = now()
WHERE slug = 'luau';

UPDATE docs SET body = replace(body,
$old$- The time of a step counts as code time, against the tick budget and the loop budget of the plan, like any other code.$old$,
$new$- The time of a step counts as code time, against the tick budget and the loop budget of the plan, like any other code. A step of a 3D world ends with that time too, however many bodies touch each other; a 2D world has a limit of pairs and looks for no more once it has them. Bodies can come and go with or without a step in between.$new$), updated_at = now()
WHERE slug = 'physics';

UPDATE docs SET body = replace(body,
$old$A world has at most 256, they count toward the synced objects of a room.$old$,
$new$A world has at most 256, they count toward the synced objects of a room. A step of the world has 200 ms, one that takes longer five times in a row ends the room with an error.$new$), updated_at = now()
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body,
$old$a room has 32 different part names at most.$old$,
$new$a room has 32 different part names at most. The id of a body and the name of a part are texts of 1 to 128 characters.$new$), updated_at = now()
WHERE slug = 'lag-compensation';
