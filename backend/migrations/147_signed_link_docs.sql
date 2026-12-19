-- A signed link proves which file, it doesn't skip the game: the gate of the files holds for it too
UPDATE docs SET body = replace(body,
    $text$`storage.url(id, { expiresIn })` gives a link that works without a key, for an hour by default and a week at most.$text$,
    $text$`storage.url(id, { expiresIn })` gives a link that works without a key, for an hour by default and a week at most. A link still follows the game: a stopped game, its overage limit and the addresses and rates set for its files hold for it too. Deleting the file, or a new token secret of the game, ends every link of it at once.$text$)
WHERE slug = 'files';
