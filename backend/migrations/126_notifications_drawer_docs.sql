-- The notifications open in a drawer, there is no page of their own
UPDATE docs SET body = replace(body,
    E'as you pick on the **Notifications** page under Account. Its groups fold and a search finds one:',
    E'as you pick in **Notifications**, a button on the Balance and the Account page that opens a drawer over the page. Its groups fold, a search finds one and a change saves by itself:')
WHERE slug = 'balance';

UPDATE docs SET body = replace(body,
    E'**Telegram** is linked on the **Account** page: **Link Telegram** opens the bot',
    E'**Telegram** is linked on top of the drawer or on the **Account** page: **Link** opens the bot')
WHERE slug = 'balance';
