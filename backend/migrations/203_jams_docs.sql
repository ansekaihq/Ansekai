-- Game jams: what a participant gets, and how the admin adds one
UPDATE docs SET body = replace(body, $old$
## Overage limits
$old$,
$new$
## Game jams

Some game jams are helped by this server: who takes part in one gets **one game more** until it is over, for free and on top of any plan, and that game has the limits of the jam. The **Plan** page has a line about them, it leads to **Game jams**.

1. Open the link you got from the host of the jam and make an account, or sign in.
2. For a jam on itch.io, press **Continue with itch.io**. We only learn the number, name and page of your account there.
3. Press **Join**. With the code of the host it opens at once. Without one it opens when a game of yours is in the submissions of the jam, an early version counts too.

4. Pick the game for it: choose the jam while you make a new game, or later under **Settings** of a game you have already.

Only that game gets the limits of the jam, each is the higher one of your plan and the jam. It doesn't count as a game of your plan, and your other games stay as they are. In several jams at once each one has a game of its own, and you can move a game from one to another. One itch.io account joins a jam once.

Unless you came on its last day, you get a mail before the end. After it the game counts as a game of your plan: loops above it stop, rooms open at its speed. If your plan has no room for all your games, the oldest ones stay open and the others stop until you pick another one. Nothing is deleted.

## Overage limits
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$| Pre-registrations | People who asked for an account while pre-registration is on, approve or reject them |
$old$,
$new$| Pre-registrations | People who asked for an account while pre-registration is on, approve or reject them |
| Game Jams | Jams whose participants get one more game with higher limits for a while, their link and who is in them |
$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$## Pre-registration

$old$,
$new$## Game jams

The page **Game Jams** of the admin side gives the participants of a jam one more game until a day you pick, with the limits you set. Their plan and their other games stay as they are, nothing is sold.

**A jam on itch.io.** Make an application at `itch.io/user/settings/oauth-apps` once, with the callback address the page shows, and put its client ID there. Then paste the address of a jam and press **Look up**: name and end come from its page. Participants prove their itch.io account by signing in there, and one itch.io account joins a jam once.

**A jam elsewhere.** Type its name and its end. Only the code counts then.

| Setting | What it does |
| --- | --- |
| Limits | Loops at once, ticks of a loop, ticks of a room and open rooms. For the one game in the jam. 0 leaves a limit to the plan, and nobody gets less than the plan. With all of them 0 the jam only gives the extra game |
| Places | How many accounts may join |
| End | When the limits go back to the plan. For a jam with a voting take the end of the voting, the games are played until then |
| Open | Closed lets nobody else in, who is in stays |
| About it, Logo, Picture | How the jam looks on the landing and on its own page. There are twenty pictures to pick from |
| On the landing | Names it on the landing page, six jams at most. The section is a part of **Landing page** and can be left out there |

**The code.** Each jam has a link with a code. Send it to the host, who mails it to everybody who joined: itch.io has a tool for that on the edit page of a jam. It doesn't belong on a public page. When it got around, **New code** ends the old one, and who is in stays. With **Pre-registration** on, the link lets people make an account at once.

Without a code the server looks whether a game of the itch.io account stands in the submissions of the jam. The list of people shows the game each of them picked. You can take somebody out, and let them in again: until then their game counts for their plan. A change of the limits or of the end reaches every game in the jam.

Add a jam once every server of the network runs this version: an older one doesn't know the limits.

## Pre-registration

$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$nobody gets an account by signing up.$old$, $new$nobody gets an account by signing up, only with the link of a game jam that still has a place.$new$) WHERE slug = 'admin-side';
