-- Google sign in of players in the docs, and the Unity package that has it
UPDATE docs SET body = replace(body,
    E'| Guest | Starts at once without an account.',
    E'| Google | Signs in with a Google account. A player who registered the same email gets it |\n| Guest | Starts at once without an account.')
WHERE slug = 'authentication';

UPDATE docs SET body = replace(body,
    E'\n## Guest cleanup\n',
    E'\n## Google\n\nThe game signs in to Google itself, with Google Identity Services in a browser or a Google sign in plugin on Android and iOS, and hands Ansekai the **ID token** it got. Ansekai checks it with the public keys of Google, it never sees a password of Google.\n\n1. Make an OAuth client in Google Cloud Console for every platform the game runs on: web, Android, iOS.\n2. Add **Google** in Authentication and paste the client IDs into **Google clients**. A token made for any other client is refused.\n3. Sign in with the token:\n\n```ts\nawait ansekai.auth.google(credential); // the ID token of Google\n\n// A guest keeps its id when it adds Google later\nawait ansekai.auth.upgradeGoogle(credential);\n```\n\nUnity has `auth.google(id_token, done)` and `auth.upgrade_google`, Godot `google(id_token)` and `upgrade_google`, the native SDK `ansekai_google` and `ansekai_upgrade_google`.\n\n- Only accounts whose email Google checked can sign in.\n- A player who registered the same email with a password gets the Google account and can use both.\n- The player stays the same when the email of its Google account changes.\n- A wrong, old or foreign token answers `invalid_google_token`.\n\n## Guest cleanup\n')
WHERE slug = 'authentication';

UPDATE docs SET body = replace(body, '#upm/v1.0.3', '#upm/v1.1.0') WHERE slug = 'unity-sdk';
