# @anteiku/web

Anteiku SDK for browser games and Node. It has no dependencies.

```ts
import { createClient, AnteikuError } from "@anteiku/web";

const anteiku = createClient({
  url: "https://your-server",
  gameKey: "key from the SDK page of the panel",
});

anteiku.auth.onChange((player) => {
  console.log(player ? `Signed in as ${player.email}` : "Signed out");
});

try {
  await anteiku.auth.register("player@example.com", "a good password");
} catch (error) {
  if (error instanceof AnteikuError && error.code === "email_taken") {
    await anteiku.auth.login("player@example.com", "a good password");
  }
}
```

The Auth module of the game must use the HTTP connection and have the email and password method on.

## Auth

| Call | Does |
| --- | --- |
| `auth.register(email, password)` | Creates a player and signs them in |
| `auth.login(email, password)` | Signs a player in |
| `auth.logout()` | Signs out, the device forgets the player even if the server can't be reached |
| `auth.me()` | Asks the server who is signed in, an expired session gives `null` |
| `auth.currentPlayer` | The player of this device, without asking the server |
| `auth.onChange(listener)` | Calls the listener now and on every change, the result stops it |

## Errors

Everything throws `AnteikuError` with `code`, `status`, `retryAfter` in seconds and a `message` for people.

## Tests

`npm test` runs without a server. `ANTEIKU_URL` and `ANTEIKU_KEY` add a run against a real one.
