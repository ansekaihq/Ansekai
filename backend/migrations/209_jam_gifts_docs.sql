-- Gifts for the people of a game jam, and who signs up with its link is in at once
UPDATE docs SET body = replace(body, $old$higher limits for a while, their link and who is in them |$old$, $new$higher limits for a while, their link, who is in them and gifts for them |$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$With **Pre-registration** on, the link lets people make an account at once.$old$, $new$Who makes a new account with the link is in the jam right away, who has one already signs in and presses **Join**. With **Pre-registration** on, the link lets people make an account at once, one for each free place.$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$A change of the limits or of the end reaches every game in the jam.
$old$,
$new$A change of the limits or of the end reaches every game in the jam.

**Gifts.** **Give a gift** beside the list gives everybody in the jam something, or only those who have a game in it. The button in a row is for that one person.

| Gift | What they get |
| --- | --- |
| A plan | Studio or Live for 1 to 24 months, without a payment. It ends by itself. A gift of the same plan that still runs gets longer. Who has this plan or a better one otherwise is skipped |
| Balance | 1 to 1000 dollars for each person, while payments are on. It pays for use above the plan, is no revenue and can't be paid out |

A gift goes out now or when the jam ends. One that waits for the end moves with it, goes to whoever is in the jam then, and can be cancelled until it starts. The server hands it out by itself, and each person gets it once with a mail about it. People you took out of the jam and banned accounts get nothing. The list of gifts shows how many got each one, and how many were skipped.
$new$) WHERE slug = 'admin-side';

UPDATE docs SET body = replace(body, $old$1. Open the link on the page of the jam, or the one you got from its host, and make an account or sign in.
2. Press **Join**. The link has the code of the jam in it, so there is nothing to type.
$old$,
$new$1. Open the link on the page of the jam, or the one you got from its host. It has the code of the jam in it, so there is nothing to type.
2. Make an account and you are in. If you have one already, sign in and press **Join**.
$new$) WHERE slug = 'plans-and-billing';

UPDATE docs SET body = replace(body, $old$ and you can move a game from one to another.
$old$, $new$ and you can move a game from one to another.

Some jams come with a gift: a plan for some months, or balance. A mail says what you got and until when. A plan you got that way ends by itself, and nothing is charged.
$new$) WHERE slug = 'plans-and-billing';
