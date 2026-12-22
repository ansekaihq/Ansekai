-- One address asks whether emails have an account only so often, and a ball glued to the feet on the floor goes back to the server

UPDATE docs SET body = replace(body, $old$| `email_taken` | That email has an account |$old$,
  $new$| `email_taken` | That email has an account; register and upgrade tell this to one address 100 times an hour in a game, then answer `rate_limited` |$new$)
WHERE slug = 'errors';

UPDATE docs SET body = replace(body, $old$on the floor a player dribbles as long as it likes.$old$,
  $new$on the floor a player dribbles as long as it pushes the ball. A body only pushes: a held object that keeps coming toward the body of its holder, a meter more than it rolls back on its own, is glued to its feet and goes back to the server the same way.$new$)
WHERE slug = 'sync';
