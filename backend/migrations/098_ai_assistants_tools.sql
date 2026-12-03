-- Two more tools for assistants: the sign in methods of a game, and the routes that call_api reaches
UPDATE docs SET body = replace(replace(body,
    '| list_games, get_game, create_game | Your games and their settings |',
    '| list_games, get_game, create_game | Your games and their settings |
| set_sign_in_methods | Turn email and password or guests on or off |'),
    '| call_api | Any other route of the panel API that your scopes allow |',
    '| list_api_routes, call_api | The routes of the panel API your scopes allow, and a call to any of them |')
WHERE slug = 'ai-assistants';
UPDATE docs SET body = replace(body,
    '| create_code, save_code | Write server code, it is saved but not live |',
    '| create_code, save_code | Write server code and the settings of a room template, it is saved but not live |')
WHERE slug = 'ai-assistants';
