# Architecture: dashboard game rooms

Front end for the Rooms section of a game's dashboard (Next.js, React). Details per function: [part-1.md](../../../../../../../guide/en/frontend-dashboard-game-rooms/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-rooms/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

```
rooms/page.tsx (server) --getGame--> RoomList (client)
                                      |-- CheatList
                                      '-- uses room-state.tsx
rooms/[templateId]/page.tsx (server) --> TemplateEditor (client)
                                      |-- ConnectionSettings
                                      |-- WorldSettings
                                      |-- SyncedObjects
                                      '-- uses room-state.tsx
```

- Server pages only read `params` (a promise) and render a client component inside `Suspense`. `rooms/page.tsx` also calls `getGame` and redirects to `/dashboard` if the game is missing.
- `room-state.tsx` is pure: types and formatting functions, no React.
- Children (`ConnectionSettings`, `WorldSettings`, `SyncedObjects`) get the value from the editor and tell it about a saved change through `onSaved`.
- `modeLabels` is exported from `connection-settings.tsx` and used by `room-list.tsx`.

## Main data flows

List polling:
```
browser --GET /api/game/rooms?id=G--> backend (via next.config rewrite)
        <-- templates, open, recent, logs, plan, tickRates, regions
every refreshMs = 2000; abort on unmount; errors set `failed`
```

Edit and publish:
```
Save draft: POST templates/save {source, graph, settings}
Publish   : save --ok--> POST templates/publish --> reload GET /api/game/room-template
code_error -> show answer.message
Connection / World card: POST templates/save with a partial body (instant)
Synced objects card: the same with syncObjects, from its own Save objects
```

## State and where it lives

- Memory only (React state and refs). No database or files in this module.
- Editor: `text`, `drawn`, `current` are refs (no re-render on typing); `setChanged` triggers the redraw.
- `ConnectionSettings` keeps `saved` (last confirmed value) and a `saving` promise chain.
- The truth lives in the backend: templates, versions, rooms, logs, cheat reports.
- Optional browser-side nothing: no local storage is used here (unclear: shared components may use it).

## Threads and locks

Single browser thread. Ordering is the only concern: `ConnectionSettings.save` chains POSTs so the last click wins. The list poll aborts its fetch in the effect cleanup. `pending` in the editor disables buttons during an action.

## How it fails and recovers

- List load fails: `failed` is set, the next poll (2 s) retries.
- Editor load fails: `router.replace` to the list.
- Action throws: "Can't reach the server..." and `pending` is cleared.
- Connection save fails: `selected` rolls back to `saved`.
- Cheat load fails: the card stays hidden.
- Publish with a save failure: nothing is published.

## Security boundaries

- The client trusts nothing: every limit (tick rate, plan, 12 KB data, 64 char name) is enforced by the backend; the front end only mirrors it for hints.
- Ownership is checked by `getGame` on the list page. The editor page does not check the game; the API decides (unclear: exact backend check).
- Open-room `data` is parsed as JSON in the browser before sending; invalid JSON is stopped.
- Error messages come from fixed tables; unknown codes become a generic text.

## Performance limits

One request per 2 s per open list page. Logs and rooms lists are rendered whole (no paging seen in this module). Cheat reports are loaded once.

## Tests

No test file exists in this module (found by grep for the module files outside the folder). Check by running the dashboard by hand.

## How to add or change

1. New template setting: field in `RoomTemplate` (`room-state.tsx`), `Settings` and `settingsOf`, `save()` body and an input in `template-editor.tsx`, an error code in `problems`; backend `templates/save` and `/api/game/room-template` must support it.
2. New close reason: `reasons` in `room-state.tsx`.
3. New cheat kind: `kinds` in `cheat-list.tsx`.
4. New connection mode: `modes` in `@/lib/modules`, the `RoomConnection["mode"]` union, `modeLabels`.
5. Poll speed: `refreshMs` in `room-list.tsx`.
6. Keep: the `key={templateId}` on the editor, the promise chain in `ConnectionSettings`, closing a `<dialog>` before `router.push`, and the two copies of `problems` in sync with backend codes.
