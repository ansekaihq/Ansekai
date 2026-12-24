-- Deleted files, sums no number holds, rooms whose home is away, and the calls between servers
UPDATE docs SET body = replace(replace(body,
$old$a file over the size `file_too_large`. $old$,
$new$a file over the size `file_too_large`. An upload brings as many bytes as it named, more of them end it with `file_too_large`, and it ends within 12 hours (`upload_too_slow`). $new$),
$old$Keeping files counts against the cloud saves of the plan. What leaves the server costs $0.08 a GB.$old$,
$new$Keeping files counts against the cloud saves of the plan. What leaves the server costs $0.08 a GB.

A deleted or replaced file leaves the cloud saves at once. Its bytes stay on the disk of the server for up to two days, so a backup of the server can still give it back; nobody can open them meanwhile.$new$), updated_at = now()
WHERE slug = 'files';

UPDATE docs SET body = replace(replace(body,
$old$clients only read it with `{ shared: true }`.$old$,
$new$clients only read it with `{ shared: true }`. A player that is deleted takes its keys along.$new$),
$old$a smaller limit drops its oldest keys at once.$old$,
$new$a smaller limit drops the keys of the game nobody used for the longest at once.$new$), updated_at = now()
WHERE slug = 'cache';

UPDATE docs SET body = replace(body,
$old$`increment` adds in one step, two devices can't lose each other's change.$old$,
$new$`increment` adds in one step, two devices can't lose each other's change. A sum bigger than a number can be (about 1.8e308) is refused with `not_a_number`, the value from before stays.$new$), updated_at = now()
WHERE slug = 'player-data';

UPDATE docs SET body = replace(replace(replace(body,
$old$| `not_a_number` | `increment` on a value that isn't a number |$old$,
$new$| `not_a_number` | `increment` on a value that isn't a number, or a sum no number can hold |$new$),
$old$| `file_too_large` | The file is over the largest size |$old$,
$new$| `file_too_large` | The file is over the largest size |
| `upload_too_slow` | The upload took longer than 12 hours |$new$),
$old$## In the other SDKs
$old$, $new$JSON goes 64 lists and objects deep at most, a deeper body is an `invalid_request`. An id is written in small letters, like the server gives it.

## In the other SDKs
$new$), updated_at = now()
WHERE slug = 'errors';

UPDATE docs SET body = replace(replace(body,
$old$- A room whose server stays quiet for 30 seconds is closed on the home.$old$,
$new$- A room whose server stays quiet for 30 seconds is closed on the home. A home that was away itself listens for 30 seconds first.$new$),
$old$A server that stops sends its last changes and gives the data back. Only a server that dies loses the changes of its last few milliseconds.$old$,
$new$A server that stops sends its last changes and gives the data back. A server that dies loses the changes of its last few milliseconds. When the home is away for a while, like for a restart, its rooms on other servers go on: what they write waits there and arrives when the home is back.

When code of the home writes a key while a change of the room to it is on its way, the home has the last word on that key. The log of the room names a change that came too late.$new$), updated_at = now()
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body,
$old$| `ANSEKAI_STORAGE_PATH` | `backend/storage` | Where files are kept |$old$,
$new$| `ANSEKAI_STORAGE_PATH` | `backend/storage` | Where files are kept |
| `ANSEKAI_KEEP_DELETED` | `172800` | Seconds the bytes of a deleted file stay on the disk. They go earlier when the disk gets short, and 2 GB of them wait for one game at most |
| `ANSEKAI_FILE_CHECK` | `86400` | Seconds between two comparisons of the files with the database |$new$), updated_at = now()
WHERE slug = 'configuration';

UPDATE docs SET body = replace(replace(replace(replace(body,
$old$Calls of the main to a member wait 3 seconds for a connection and 15 for an answer.$old$,
$new$Calls of the main to a member have 15 seconds in all, 3 of them for the connection. A change that may have arrived isn't sent a second time, the panel then says that the server doesn't answer. An answer has 32 MB at most.$new$),
$old$- The address of a member comes from its packets, DNS is only asked for a member nobody heard from yet.$old$,
$new$- The address of a member comes from its packets, DNS is only asked for a member nobody heard from yet. A name server that is slow or doesn't answer takes nobody out: calls wait 3 seconds for it at most, and the firewall keeps the last address of a member. An address that changes stays open for 10 more minutes.$new$),
$old$A remembered home that stops answering is forgotten and asked about again.$old$,
$new$A remembered home that stops answering is forgotten and asked about again. For a home the admin took out of the network the answer is `503` with `node_down` in place of an address, nobody is sent there.$new$),
$old$The member that is out never gets it.$old$,
$new$The member that is out never gets it. From then on the main sends it nothing, no accounts and no requests of the panel, and every member closes its connections with it.$new$), updated_at = now()
WHERE slug = 'cluster';
