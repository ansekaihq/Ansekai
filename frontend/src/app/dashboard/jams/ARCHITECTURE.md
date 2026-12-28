# Game jams in the web app: architecture

Detailed docs: [guide/en/frontend-jams](../../../../../guide/en/frontend-jams/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Server side: [backend/src/jams](../../../../../backend/src/jams/ARCHITECTURE.md).

## What it is

The screens around the game jams this server helps. This folder has the page of the panel, the other parts stand where their kind stands: `app/jam/[slug]`, `components/site/jam-cards.tsx`, `components/jams`, `app/[admin]/jam*.tsx`, `app/dashboard/plans/plan-jams.tsx`.

## Data flow

```
landing            -> fetchShownJams -> GET /api/jams/shown -> JamCards -> /jam/<name>
/jam/<name>?code=  -> proxy.ts (404 without such a jam) -> GET /api/jam -> sign up or sign in, with the way back kept
/dashboard/jams    -> GET /api/jams -> JamsView -> itch.io and back -> POST /api/jams/join -> router.refresh()
a new game         -> user.jamPlaces -> JamChoice -> POST /api/games with the jam
settings of a game -> GET /api/game (its jam, the jams of the account) -> JamChoice -> POST /api/jams/game
admin              -> jamServer.ask -> /api/admin/jams/* ; the logo goes as an image after the jam was saved
```

## State

- The server knows everything that counts. The browser only keeps which strip or jam is open, what is typed and what is picked but not saved.
- `sessionStorage`: the way back after a sign in, and a typed code while itch.io is open.
- Every screen of the panel is keyed with `bfcacheId`, a page that comes back starts with fresh answers.

## Pictures

Twenty in `public/jams/`, listed in `lib/jam-scenes.ts` with their colors. The admin picks by id, the server only keeps the id. An id nobody knows any more falls back to a picture by the name of the jam.

## Security boundaries

- The code of a jam is never drawn on a page. It comes in the address and goes on to the sign up or the join.
- After a sign in `safeReturn` only follows a jam with a clean name and code.
- A page with a code in its address isn't listed by search engines.
- The logo is a picture of the admin, drawn as an `img` alone.

## How to add or change

- **Another picture:** three files, a line in `jamScenes`, a look at the strip, the page and the drawer.
- **Another limit:** `JamLimits`, `gains`, a text in `landing.ts` (both languages), a field in `jam-editor.tsx`, and the server.
- **Another order of the landing:** the section in `app/page.tsx` and `sectionOrder` in `lib/landing.ts`.
