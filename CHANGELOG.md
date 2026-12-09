# Changelog

## 1.3.0

- Google sign in for players: a game turns on Google in Authentication and adds the OAuth client IDs of its platforms. The client sends the ID token it got from Google to `/api/players/google` or `auth.google`, the server checks it with the public keys of Google. A player who registered the same email gets the Google account, and a guest can add one with `auth.upgrade` and keep its id.
- The Users list marks players who sign in with Google.
- A Google player has no password: signing in with a password answers `invalid_credentials` like a wrong one, before the server could fail on it.
- The security mail of a guest cleanup change says so, before it said that the token settings changed.

Earlier versions are on the releases page of GitHub.
