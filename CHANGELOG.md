# Changelog

## Unreleased

- Stored files open in the browser only when they are pictures, audio, video, plain text or JSON, anything else downloads. Every file comes with `Content-Security-Policy: sandbox`: an HTML or SVG file someone uploaded could run its script on the site with the session of whoever opened its link.
- No other site can put the panel in a frame (`X-Frame-Options: DENY`, `frame-ancestors 'none'`): a hidden frame of the consent page of AI assistants could take a click meant for something else. Caddy sends HSTS on the site and the docs, and the panel no longer says it runs on Next.js.
- Limits that count per address count an IPv6 client by its /64: a line of IPv6 has billions of addresses, a new one for each sign in try was never limited.
- The release state of root moved to `/var/lib/ansekai-release`, the log of a take is there too. Root writes its files in `/var/lib/ansekai` by renaming a new file over the old one: the server owns that folder and could have put a link there to take a write of root. A server moves its old state over on its next install.

## 1.3.0

- Google sign in for players: a game turns on Google in Authentication and adds the OAuth client IDs of its platforms. The client sends the ID token it got from Google to `/api/players/google` or `auth.google`, the server checks it with the public keys of Google. A player who registered the same email gets the Google account, and a guest can add one with `auth.upgrade` and keep its id.
- The Users list marks players who sign in with Google.
- A Google player has no password: signing in with a password answers `invalid_credentials` like a wrong one, before the server could fail on it.
- The security mail of a guest cleanup change says so, before it said that the token settings changed.

Earlier versions are on the releases page of GitHub.
