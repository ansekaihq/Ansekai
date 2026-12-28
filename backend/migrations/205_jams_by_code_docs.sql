-- The code is the only way into a game jam, and its link may stand on the page of the jam
UPDATE docs SET body = replace(body, $old$1. Open the link you got from the host of the jam and make an account, or sign in.
2. For a jam on itch.io, press **Continue with itch.io**. We only learn the number, name and page of your account there.
3. Press **Join**. With the code of the host it opens at once. Without one it opens when a game of yours is in the submissions of the jam, an early version counts too.

4. Pick the game for it:$old$,
$new$1. Open the link on the page of the jam, or the one you got from its host, and make an account or sign in.
2. Press **Join**. The link has the code of the jam in it, so there is nothing to type.
3. Pick the game for it:$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$ and you can move a game from one to another. One itch.io account joins a jam once.$old$, $new$ and you can move a game from one to another.$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$**A jam on itch.io.** Make an application at `itch.io/user/settings/oauth-apps` once, with the callback address the page shows, and put its client ID there. Then paste the address of a jam and press **Look up**: name and end come from its page. itch.io keeps some servers off its pages. Then type name and end by hand and leave the address in: people still sign in with itch.io, and only the code lets them in. Participants prove their itch.io account by signing in there, and one itch.io account joins a jam once.

**A jam elsewhere.** Type its name and its end. Only the code counts then.$old$,
$new$**A jam on itch.io.** Paste its address and press **Look up**: name and end come from its page. itch.io keeps some servers off its pages. Then type name and end by hand and leave the address in.

**A jam elsewhere.** Type its name and its end. It needs no page.$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$**The code.** Each jam has a link with a code. Send it to the host, who mails it to everybody who joined: itch.io has a tool for that on the edit page of a jam. It doesn't belong on a public page. When it got around, **New code** ends the old one, and who is in stays.$old$,
$new$**The code.** Each jam has a link with a code, and that is the only way in. Ask the host to put it on the page of the jam, once and for everybody. Whoever opens it can take a place, so the places say how many come in at most. **New code** ends the old link, and who is in stays.$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$Without a code the server looks whether a game of the itch.io account stands in the submissions of the jam. The list of people shows$old$, $new$The list of people shows$new$) WHERE slug = 'admin-side';
