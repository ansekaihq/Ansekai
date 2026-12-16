-- A member opens a room on another server only for a game it is the home of, the server asks the main
UPDATE docs SET body = replace(body, $text$let players into a room or close it for a game it isn't the home of$text$, $text$open a room, let players into one or close it for a game it isn't the home of$text$) WHERE slug = 'cluster';
