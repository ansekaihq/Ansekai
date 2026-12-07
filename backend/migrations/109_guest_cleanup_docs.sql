-- The guest cleanup of Authentication in the docs
UPDATE docs SET body = replace(body,
    E'\n## Tokens\n',
    E'\n## Guest cleanup\n\nA guest nobody can come back to stays forever: a player who tried the game once, cleared the browser or deleted the app. **Guest cleanup** in Authentication deletes the guests nobody saw for a number of days, 30 to 3650, with their saves and files. It is off until you turn it on.\n\n- Only guests go. A player who added an email stays, however long they are away.\n- A guest is seen when it signs in or makes a call, so a guest that still plays never goes.\n- The panel shows how many guests would go with the days you pick before you save.\n- The server checks every hour. A deleted guest can''t be brought back.\n- While a game is stopped its clock stands still, guests don''t go for the days nobody could play.\n\n## Tokens\n')
WHERE slug = 'authentication';
