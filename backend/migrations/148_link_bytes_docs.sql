-- A signed link is of the file as it was: new bytes or another access end the links made before
UPDATE docs SET body = replace(body,
    $text$Deleting the file, or a new token secret of the game, ends every link of it at once.$text$,
    $text$Deleting the file, new bytes in it, another access, or a new token secret of the game ends every link made before at once.$text$)
WHERE slug = 'files';
