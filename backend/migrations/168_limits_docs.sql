-- The limits of worlds, files and projects as they are now

UPDATE docs SET body = replace(body, $old$| Triangles of all meshes | 2 million |$old$,
  $new$| Triangles of all meshes | 2 million |
| Vertices of all meshes | 6 million |
| Points of all convex shapes | 1 million |
| Samples of all heightfields | 16.8 million, four of the largest |$new$), updated_at = now()
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body, $old$| Bytes of all worlds of a game | 512 MB |$old$,
  $new$| Bytes of all worlds of a game | 512 MB |
| Memory of a version, and of the worlds of all open rooms of a game on one server | 256 MB |
| Uploads of a game | one at a time, 120 in an hour |$new$), updated_at = now()
WHERE slug = 'worlds';

UPDATE docs SET body = replace(body, $old$Uploads that are off answer `uploads_disabled`, a file over the size `file_too_large`.$old$,
  $new$Uploads that are off answer `uploads_disabled`, a file over the size `file_too_large`. A game keeps 10,000 files, or one for every 16 KB of the cloud saves of its plan when that is more; above it an upload answers `too_many_files`, like a player over its own number.$new$), updated_at = now()
WHERE slug = 'files';

UPDATE docs SET body = replace(body, $old$| `storage_full` | The cloud saves of the plan are full |$old$,
  $new$| `storage_full` | The cloud saves of the plan are full |
| `too_many_files` | The player or the game has as many files as it may |$new$), updated_at = now()
WHERE slug = 'errors';

UPDATE docs SET body = replace(body, $old$| `rate_limited` | Too many calls, wait `retryAfter` seconds |$old$,
  $new$| `rate_limited` | Too many calls or too many wrong passwords, wait `retryAfter` seconds |$new$), updated_at = now()
WHERE slug = 'errors';

-- Signing in: wrong passwords of players, tokens of Google and the codes in mails
UPDATE docs SET body = replace(body, $old$- Only accounts whose email Google checked can sign in.$old$,
  $new$- Only accounts whose email Google checked can sign in.
- An ID token signs in once. The same client may send it again for 2 minutes, after that the game asks Google for a new one.$new$), updated_at = now()
WHERE slug = 'authentication';

UPDATE docs SET body = replace(body, $old$## Google

The game signs in$old$, $new$## Wrong passwords

Every game counts them, with limits of its own or without: after 10 for one player from one address in 15 minutes, or 50 for any players of the game, that address waits and gets `rate_limited` with `retryAfter`. A player that got 50 from everywhere has 3 tries from each address, so nobody can lock it out. Right passwords never count, many players may sign in from one address at once.

## Google

The game signs in$new$), updated_at = now()
WHERE slug = 'authentication';

UPDATE docs SET body = replace(replace(body, $old$The right password sends a code of six digits to the email of the account$old$,
  $new$The right password sends a code of eight letters and digits to the email of the account$new$),
  $old$and one email gets at most five codes in 15 minutes.$old$,
  $new$and one email gets at most five mails while a code works; asking again then takes the code of the newest one.$new$), updated_at = now()
WHERE slug = 'configuration';

UPDATE docs SET body = replace(body, $old$Until the setup is done, the site answers only the machine it runs on. Open `http://localhost:3000` there:$old$,
  $new$Until the setup is done, the site answers only the machine it runs on. A server that `install.sh` installed also asks for the setup code it printed, `ANSEKAI_SETUP_TOKEN` in `/etc/ansekai/ansekai.env`. Open `http://localhost:3000` there:$new$), updated_at = now()
WHERE slug = 'installing';
