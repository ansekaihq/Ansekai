-- The notices moved to their own page, and spending is followed with a curve the developer draws
UPDATE docs SET body = replace(body,
    E'## Notices\n\nEach notice goes by email, to Telegram, to both or nowhere, as you pick on the Balance page:',
    E'## Notifications\n\nEach notification goes by email, to Telegram, to both or nowhere, as you pick on the **Notifications** page under Account. Its groups fold and a search finds one:')
WHERE slug = 'balance';

UPDATE docs SET body = replace(body,
    E'| Spending speeds up | An hour costs more than a number of times the usual hour of the week, 3× by default |',
    E'| Spending passes your curve | The month costs more than the curve you draw allows by then |')
WHERE slug = 'balance';

UPDATE docs SET body = replace(body,
    E'A notice comes once and again only after it cleared, like a balance that went up again.',
    E'A notification comes once and again only after it cleared, like a balance that went up again.\n\n### The curve\n\nThe curve is a chart of the month: what it cost so far in green, the month before as a dashed line, and your curve with five points on the start, the quarters and the end of the month. Drag a point up or down, or use the arrow keys on it; a point never goes under the one before it. Without a curve of your own it goes straight to a quarter above the month before, $10 at least.')
WHERE slug = 'balance';
