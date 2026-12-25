-- Code the server ended with rests by its game and not by its bytes, and the files of an account count together
UPDATE docs SET body = replace(body,
$old$When the server itself ends twice in a day while the same code runs, that code doesn't run again until it changes or the server gets a new version, and the log says so.$old$,
$new$When the server itself ends twice in a day while code of a game runs, the code of that game rests on this server for a day, and longer when it happens again; the log says so, and its loops start again by themselves after that. A new version of the server starts over.$new$), updated_at = now()
WHERE slug = 'luau';

UPDATE docs SET body = replace(body,
$old$A game keeps 10,000 files, or one for every 16 KB of the cloud saves of its plan when that is more; above it an upload answers `too_many_files`, like a player over its own number.$old$,
$new$An account keeps 10,000 files in all of its games on a server together, or one for every 16 KB of the cloud saves of its plan when that is more; the files of a deleted game count until they are gone. Above it an upload answers `too_many_files`, like a player over its own number.$new$), updated_at = now()
WHERE slug = 'files';

UPDATE docs SET body = replace(body, $old$| `too_many_files` | The player or the game has as many files as it may |$old$, $new$| `too_many_files` | The player or the account has as many files as it may |$new$), updated_at = now()
WHERE slug = 'errors';
