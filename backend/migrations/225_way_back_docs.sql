-- The files of players in the locked copies, bringing a server back out of one, and moving one to another machine
UPDATE docs SET body = replace(body, $old$With a backup key of the owner each server locks a copy of its database, its settings and its certificates every night and signs it. Two other servers$old$,
$new$With a backup key of the owner each server locks a copy of its database, its settings, its certificates and the files of players every night and signs it. A file is locked once and travels once, in a pack with others. Two other servers$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$A copy leaves by its age alone, so a server that was broken into can't push the good ones out.$old$,
$new$A copy leaves by its age alone, so a server that was broken into can't push the good ones out. It stays for four weeks at most, on the servers and on the computer of the owner, and only the newest three stay until newer ones come. So an account that was deleted is in no copy after four weeks.$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$`deploy/restore.sh` on the computer of the owner makes the keys, shows which copies are where and opens one to try it, the README of the `deploy` folder says how and how to bring a server back.

A server that is gone costs what happened since its last copy, and the files of players on it. A main$old$,
$new$`deploy/restore.sh` on the computer of the owner makes the keys, shows which copies are where and opens one to try it. The README of the `deploy` folder says how.

**When a server is gone** it costs what happened since its last copy. `restore.sh node <name> admin@<new machine>` brings it back on an empty machine under its own name, `restore.sh main` does that for the main and needs the root key of the releases. A run that was cut goes on with the same command.

**A node that lives moves** with `restore.sh move <name> admin@<new machine>`: the new machine is prepared while the server runs, then its rooms end, it stands still for a minute or two and goes on there with everything it had. The computer it runs on has to stay on until the end. `--back` takes it back to the old machine until `--done` empties that one.

**After a break in** the node comes back with `--sign-out`. It gives up its keys and joins again with a code: type its name under **Add a server** on the Network page and press that it joins again. The keys from before open nothing from then on, and its games stay on it.

There is never more than one machine of a server. Once a minute each asks its own name who is there, and one that hears a later life of itself, signed with its own key or with your root key, stops and stays down.

A main$new$), updated_at = now() WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$With two servers or more each one can keep locked copies of two others, for the day a machine is gone, see [Copies on other servers](cluster#copies-on-other-servers).$old$,
$new$With two servers or more each one can keep locked copies of two others, for the day a machine is gone or you want another one, see [Copies on other servers](cluster#copies-on-other-servers).$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$and 2 GB or 10,000 of them wait for one game at most |
$old$, $new$and 2 GB or 10,000 of them wait for one game at most |
| `ANSEKAI_COPY_FILES_MB` | 5 GB or a tenth of the disk | Megabytes for the locked files of players in the [copies on other servers](cluster#copies-on-other-servers): for the ones of this server, and here again for each server whose copies it keeps |
$new$), updated_at = now() WHERE slug = 'configuration';
