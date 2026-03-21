# Basic site

A small site that signs players in with the web SDK. It needs no build tool.

1. Start Anteiku, then create a game in the panel.
2. In the Auth module of the game, add the email and password method and keep the HTTP connection.
3. Copy the game key from the SDK page.
4. Run this in `SDKs/web`:

```sh
npm install
npm run example
```

5. Open the address it prints and paste the game key.

`app.js` is the file to read, it shows sign in, sign up, sign out, a saved session and errors.

The port is 5173, `PORT=8080 npm run example` changes it.
