# frontend-dashboard-game-down — part 1: the "game is down" page

## What this part is

Ansekai is a game backend. A game lives on a *node* (a server in one region). The *main* is the central server that keeps the list of games and accounts. The panel (the dashboard website, in `Ansekai/frontend`, written with Next.js) talks to the main.

This part is one small page: `/dashboard/games/<gameId>/down`. It is the page a user sees when the node that holds their game does not answer. It tells the user what is going on and gives a "Try again" button. It does not touch the game itself. It only reads the list of games from the main.

There are two messages:
- The game is **pending**: it was just created and its node has not accepted it yet. The main keeps trying for two minutes. After that the game is dropped and the user can create it again.
- The game is **down**: the node used to work but stopped answering. Nothing is lost; the pages come back when the node comes back.

## How it works from start to finish

```
user opens /dashboard/games/<id>/...  (any game page)
   -> page calls getGame(id)  (frontend/src/lib/auth.ts)
   -> main answers 503 (node does not answer / game not taken yet)
   -> getGame calls redirect("/dashboard/games/<id>/down")
   -> DownPage renders -> Down (inside Suspense)
        -> getGames()  (main: GET /api/games, uses the list, not the node)
        -> find game by id; not found -> redirect("/dashboard")
        -> show name, region, and the pending or down card
   -> user clicks "Try again" -> link to /dashboard/games/<id>
        -> if the node is back, the real page opens; if not, redirect here again
```

The only caller of this route is `getGame` in `lib/auth.ts` (it redirects here on HTTP 503). The "Try again" link goes back to the game page, which makes the loop.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/down/page.tsx` — the page itself (server component)

A Next.js server component file. It imports `Link`, `redirect`, `Suspense`, the `getGames` helper, and the shared style file `../game.module.css` (the CSS module of the game pages). Nothing here is a client component; no state, no browser code.

#### `metadata` (exported constant)
Next.js page metadata. Sets the browser tab title to "Game · Ansekai". Read by Next.js itself.

#### `Down({ params })` (private async function component)
- Parameter: `params`, a Promise of `{ gameId: string }` (Next.js passes route params as a Promise, so it is awaited first).
- Reads the games with `getGames()` and finds the one whose `id` equals `gameId`.
- Why `getGames` and not `getGame`: a comment in the code says the list of games lives on the main, so this page opens even when the game's node does not answer. `getGame` would redirect to this very page again (a loop).
- If the game is not in the list (wrong id, or the game was dropped after the pending time ran out, or it belongs to another account), it calls `redirect("/dashboard")`.
- Otherwise it renders: an `h1` with the game name (`styles.title`), a `p` with the region (`styles.subtitle`), and a card `div` (`styles.downCard`, `role="status"` so screen readers announce it).
- Inside the card, depending on `game.pending`:
  - `true`: bold "This game is still opening." and a text saying the server in the region did not answer yet, Ansekai keeps trying for two minutes, then the game is dropped and can be created again.
  - `false`: bold "This node has a problem, we are working on it." and a text saying the server in the region stopped answering, nothing of the game is lost, its pages come back with the server.
- A `Link` with class `button`, text "Try again", to `/dashboard/games/<id>`.
- Side effects: one network request to the main (inside `getGames`, `cache: "no-store"`, so it is never cached). No database, no files.
- Edge cases: `getGames` throws an Error if the main does not answer OK (not 2xx); then the Next.js error page shows. The `game.down` field exists on the `Game` type but this page does not read it: any game that reaches this page and is not pending is described as "down" (unclear: whether the main sends `down: false` for a game that reaches here; the page does not check).
- The "two minutes" number is written in the text, not read from a constant. It must match what the main really does (unclear: the main code was not read in this part).

#### `DownPage({ params })` (default export)
- The real page Next.js calls. Type `PageProps<"/dashboard/games/[gameId]/down">` is a Next.js generated type for typed routes.
- It wraps `Down` in `<Suspense fallback={null}>`. Because `Down` awaits data, Suspense lets Next.js stream the page; while waiting, nothing is shown (fallback is `null`).
- Called by: Next.js router only.

### Related styles (in `../game.module.css`, not in this folder)
- `.downCard`: grid card, max width 34rem, rounded, `var(--card)` background.
- `.downCard b`: red bold heading with a red dot drawn by `::before`.
- `.downCard p`: softer text colour (`var(--ink-soft)`).
- `.title` and `.subtitle` are the shared game page heading styles.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `metadata.title` | "Game · Ansekai" | Tab title |
| Pending wait (text only) | two minutes | What the user is told; the retry is done by the main |
| Redirect when game missing | `/dashboard` | Where the user goes if the id is not in their list |
| Try again target | `/dashboard/games/<id>` | The normal game page |
| `cache` in `getGames` | `no-store` | The list is fetched fresh every time |

## Things that bite

- Never use `getGame` on this page. It redirects to `/down` on 503, so you would loop forever. Use `getGames` (served by the main only).
- The text "two minutes" is a hard-coded string. If the main changes its retry time, change the text too.
- `game.down` is not used here; only `game.pending` picks the message.
- A missing game silently redirects to the dashboard; the user gets no explanation.
- `params` is a Promise; forgetting `await` breaks the page.

## How to change it

1. To change the wording: edit the strings inside `Down` in `down/page.tsx`. Keep the `&apos;` escapes for apostrophes in JSX.
2. To change the look: edit `.downCard` rules in `frontend/src/app/dashboard/games/[gameId]/game.module.css`.
3. To show a third state (for example "locked"): add a field to the `Game` type in `frontend/src/lib/auth.ts` (and send it from the main), then add one more branch in `Down`.
4. To send users here from another place: call `redirect(`/dashboard/games/${encodeURIComponent(id)}/down`)` the way `getGame` in `lib/auth.ts` does.
