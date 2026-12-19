-- A room sends a bounded amount in one step, moveTo takes a time a float can hold, insecure_tls only skips the check of this machine
UPDATE docs SET body = replace(body,
    $text$| `ansekai.room.broadcast(message)` | Sends a table to every player |$text$,
    $text$| `ansekai.room.broadcast(message)` | Sends a table to every player. A step sends at most 1000 messages and 4 MB, a broadcast counts once for each player |$text$)
WHERE slug = 'rooms';

UPDATE docs SET body = replace(body,
    $text$| `body:moveTo(position, seconds)` | A kinematic body gets there in the next step and pushes what is in the way |$text$,
    $text$| `body:moveTo(position, seconds)` | A kinematic body gets there in the next step and pushes what is in the way, `seconds` is between 1/240 and 3600 |$text$)
WHERE slug = 'physics';

UPDATE docs SET body = replace(body,
    $text$`insecure_tls = 1` skips the check entirely, never ship a game with it.$text$,
    $text$`insecure_tls = 1` skips the check for a server on this machine (localhost and 127.x), any other host is still checked. Never ship a game with it.$text$)
WHERE slug = 'native-sdk';
