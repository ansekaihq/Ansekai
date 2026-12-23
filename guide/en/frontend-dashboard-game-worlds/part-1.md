# frontend-dashboard-game-worlds — part 1: the Worlds pages of the game dashboard

## What this part is

Ansekai is a backend for games. A **game** has **rooms** (live matches), and a room is opened from a **room template**. A **world** is the still "collision" of a level: floors, walls, terrain, ramps. A room template can open its rooms with a world, and the server checks every move of a synced object (a "sync" object, see AnsekaiSync) against that world. The **dashboard** (also called the panel) is this Next.js web app where a developer manages the game.

This part is the Worlds area of the dashboard, under `/dashboard/games/[gameId]/worlds`. It has two screens:

1. The **list** (`worlds/page.tsx` + `world-list.tsx`): all worlds of the game, with a "New world" dialog.
2. The **world page** (`worlds/[worldId]/...`): either a **viewer** (a read-only 3D drawing, for worlds exported from Unity or Godot, called "locked") or an **editor** (for worlds made in the panel). The editor lets you add boxes, spheres, capsules and cylinders, move them with a gizmo (the little arrows in the 3D view), type numbers, undo/redo and save a new **version**.

Every save creates a new version of the world (v1, v2, ...). The world file is a binary format read and written by `@/lib/world-file` (`readWorld`, `writeWorld`); that library is not part of this chunk. All server work goes through Next API routes under `/api/game/world...` (also not in this chunk). Drawing is done with three.js, loaded lazily with `import()` so it is only downloaded on these pages.

## How it works from start to finish

```
worlds/page.tsx  --> getGame() (redirect if none) --> <WorldList>
   WorldList: GET /api/game/worlds?id=  -> cards
              "New world" dialog -> POST /api/game/worlds/create -> router.push(worlds/<id>)

worlds/[worldId]/page.tsx --> <WorldViewer>
   WorldViewer: GET /api/game/world?id=&worldId=  (redirect to list on failure)
     world.locked?
       yes -> <WorldScene url=.../api/game/world/file?...&version=N>   (read only, 3D lines)
       no  -> <WorldEditor>   (children = Templates / Versions / Delete cards)
                 GET file of opened version -> readWorld -> fromBody -> Shape[]
                 <EditorScene shapes selected mode ...>  (three.js, gizmo)
                 Save: shapes.map(toBody) -> writeWorld -> base64 -> POST /api/game/worlds/save
                       -> onSaved(version) -> viewer refetches the world
```

Data flows in a circle in the editor. `WorldEditor` owns the state (`shapes`, `selected`, history). `EditorScene` only draws that state and reports user actions back (`onPick`, `onMoved`). When the gizmo drag ends, `EditorScene` calls `onMoved(id, change)`, `WorldEditor.change` makes a new shape list, `commit` puts it in the history, React re-renders and `EditorScene` syncs the three.js objects.

## Files

### `worlds/page.tsx` — server page of the list

A Next.js server component. It sets the page title and renders the heading and the `WorldList`.

#### `metadata`
Title "Worlds · Ansekai".

#### `Worlds({ params })` (async, private)
Awaits `params` (a Promise in this Next version), calls `getGame(gameId)` from `@/lib/auth`. If no game (not found or not yours) it `redirect("/dashboard")`. Otherwise renders the title, a subtitle explaining what worlds are, and `<WorldList gameId={game.id} />`.

#### `WorldsPage` (default export)
The route component. Wraps `Worlds` in `Suspense` with a `null` fallback, because reading `params` is async. Called by Next only.

### `worlds/world-list.tsx` — client list of worlds and the "New world" dialog

Marked `"use client"`. Also exports shared helpers used by other files: `World`, `engineLabels`, `bytes`. `world-settings.tsx` in the rooms area imports the `World` type, and `world-viewer.tsx` imports `bytes`, `engineLabels` and `World`.

#### `World` (type)
One row of the list: `id`, `name`, `engine` (`"panel" | "unity" | "godot"`), `locked` (true for exported worlds), `version` (newest; 0 means empty), `updatedAt`, and `size`, `bodies`, `triangles` (each can be `null` when there is no version yet).

#### `Limits` (private type)
`{ worlds, bytes, fileSize }`, sent by the server in the list response. Only `worlds` and `bytes` are shown; `fileSize` is read but unused here.

#### `engineLabels`
Map from engine id to a display label: Panel, Unity, Godot. Used in the list cards and the viewer.

#### `problems` (private)
Maps server error codes of the create call to text: `name_taken`, `invalid_name`, `too_many_worlds` (the message says 20 worlds per game; that number is hard-coded in the text, the real limit comes from the server).

#### `bytes(count)`
Formats a byte count: 1 MB or more gives "N MB" (one decimal unless whole), smaller gives "N KB" (at least 1 KB). Pure function. Called by the list and the viewer.

#### `WorldList({ gameId })`
Client component. State: `worlds` (null while loading), `used` bytes, `limits`, `name`, `pending`, `problem`. A `ref` holds the `<dialog>`.
- On mount (and when `gameId` changes) it GETs `/api/game/worlds?id=<gameId>` and stores `worlds`, `bytes`, `limits`. If the response is not ok it silently shows nothing (no error text).
- Shows a hint line "X of N worlds, A of B kept" plus a reminder that Unity/Godot exports are locked.
- No worlds: a card "No world yet" with a "+ New world" button and instructions for exporting from Unity or Godot ("Ansekai -> Export scene"; a deploy key that can write is enough).
- With worlds: a grid of cards. Each card links to the world page and shows a coloured letter (`toneOf(name)`), the name, "Empty" or `v<version>`, and bodies, triangles, size, a footer ("From Unity · locked" or "Made here", plus `timeAgo`) and a "View" link. A last tile opens the dialog.
- `create(event)` (inner function): prevents the form submit, sets `pending`, POSTs JSON `{ gameId, name: name.trim() }` to `/api/game/worlds/create`. On failure shows `problems[error]` or a generic text. On success `router.push` to the new world page (the page then opens the editor because the new world is not locked). The dialog is closed by navigating away.
- The dialog uses the native `<dialog>` element: `showModal()` to open, `close()` on Cancel; `onClose` clears the problem. Input has `maxLength={64}`. The "Make it" button is disabled while pending or the name is blank.
- Edge: the name field is not cleared after a failed attempt; it is also not cleared after success, but the page changes anyway.

### `worlds/[worldId]/page.tsx` — server page of one world

#### `metadata`
Title "World · Ansekai".

#### `Viewer({ params })` (async, private)
Awaits `params`, renders `<WorldViewer key={worldId} gameId worldId />`. The `key` makes React rebuild the whole viewer (and its state) when the world id changes.

#### `WorldPage` (default export)
Wraps `Viewer` in `Suspense` (null fallback). Uses the generated `PageProps` type for the route.

### `worlds/[worldId]/shapes.ts` — the editor's shape model and its conversion to and from the file body

Pure TypeScript, no React. The editor thinks in degrees and in whole capsule height. The file format thinks in quaternions and "half of the straight part", like the server. This file converts between them.

#### `Vec`
`[number, number, number]`.

#### `Kind`, `Motion`
`Kind` = `"box" | "sphere" | "capsule" | "cylinder"`. `Motion` = `"still" | "dynamic" | "kinematic"`. Still is a wall. Dynamic is pushed around by physics in every room. Kinematic is moved only by the room's code (like a door).

#### `Shape`
One shape in the editor: `id` (editor only, not saved), `name`, `kind`, `position`, `turn` (degrees around x, y, z), `size` (used by boxes), `radius` (non-box), `height` (capsule or cylinder, end to end), `motion`, `key` (a name the room code uses to find a moving object) and `mass`. Every shape carries all fields, even the ones its kind ignores, so changing nothing loses nothing.

#### `maxObjects` = 256
Most shapes that move (dynamic or kinematic) in one world. Checked in `world-editor.tsx` (`setMotion`, `duplicate`).

#### `keyPattern`
`/^[A-Za-z0-9_-]{1,64}$/`. Valid key: 1 to 64 letters, digits, `-`, `_`.

#### `radians`, `degrees` (private)
Unit conversion. `degrees` also rounds to 2 decimals.

#### `quaternion([x, y, z])` (private)
Euler angles in degrees (order x then y then z, the same as three.js "XYZ") to a quaternion `[x, y, z, w]`. Used by `toBody`.

#### `euler([x, y, z, w])` (private)
The reverse: quaternion to degrees. It builds some matrix entries, clamps `m13` into -1..1 before `asin`, and handles gimbal lock (when `|m13|` is almost 1) by setting z to 0. Used by `fromBody`. Rounded to 2 decimals, so a round trip can differ by tiny amounts.

#### `toBody(shape)`
Shape to `WorldBody` (the file's record). Box: `halfExtents` = size / 2. Sphere: `radius`. Capsule: `halfHeight = max(height/2 - radius, 0.01)` (half of the straight part). Cylinder: `halfHeight = height / 2`. Adds `motion`, `key`, `mass` only when not still. Called when saving (`shapes.map(toBody)`).

#### `fromBody(body, id)`
`WorldBody` to `Shape`, or `null` for shapes the editor cannot edit (convex, mesh, heightfield). Comment says a panel world never has those. Missing `motion` means "still", missing `key` means "", missing `mass` means 1. Capsule `height = (halfHeight + radius) * 2`. Edge: if a file made elsewhere had such shapes, `flatMap(... ?? [])` in the editor silently drops them, and saving would lose them.

#### `newKey()`
Random 12-character hex string from 6 random bytes (`crypto.getRandomValues`). Used for new moving shapes and duplicates.

#### `presets`
List of what the add bar offers: Box, Sphere, Capsule, Cylinder, Ramp. Each has `id`, `label` and `make(at)` that returns a shape (without `id` and `name`) standing on the ground at the camera target `[x, _, z]`. Box y 0.5, sphere y 0.5 radius 0.5, capsule y 0.9 radius 0.4 height 1.8, cylinder y 1 radius 0.5 height 2, ramp is a 4x0.4x6 box at y 0.8 turned -15 degrees around x. All start "still", mass 1. The preset `id` doubles as the name base.

#### `nextName(shapes, base)`
Returns "Base 1", "Base 2", ... the first not used by any shape. Used by add and duplicate.

### `worlds/[worldId]/editor-scene.tsx` — the 3D scene of the editor (three.js)

Client component. It draws shapes as edge lines, lets you click to pick, and attaches a `TransformControls` gizmo to the picked shape. It does not own the shapes; it gets them as props.

#### Colour constants
`lineColor` 0xc9c3e6 (still lines), `movingColor` 0x9b8cff (moving shapes, brand colour), `pickedColor` 0xffffff (picked shape lines).

#### `Mode`
`"translate" | "rotate" | "scale"`, the gizmo tool. Exported, used by the editor.

#### `SceneApi`
What the toolbar can ask of the scene: `target()` (where the camera looks; a new shape goes there) and `look("perspective" | "top")`.

#### `Props` (private type)
`shapes`, `selected`, `mode`, `snapMove`, `snapTurn`, `onApi`, `onPick`, `onMoved`.

#### `Three`, `Drawn` (private types)
`Three` is the type of the lazily loaded three module. `Drawn` = `{ group, signature }`: the group in the scene and a string describing what it was built from.

#### `toDegrees(value)`, `round(value)` (private)
Radians to degrees rounded to 2 decimals; and plain rounding to 2 decimals. Used when reading back the gizmo result.

#### `build(THREE, shape, picked)` (private)
Makes the geometry for the shape (box, sphere 16x10, capsule with straight part `max(height - 2*radius, 0.01)`, cylinder 16 sides), then a `Group` with two children: child 0 is the edge lines (`LineSegments` of `EdgesGeometry`), child 1 is an invisible `Mesh` used for click detection (opacity 0.18 when picked, otherwise 0, `depthWrite: false`). `group.userData.id` = the shape id. Colour: white if picked, brand colour if moving, light otherwise. Child order matters: the click code reads `children[1]`.

#### `dispose(group)` (private)
Walks the group and disposes geometry and material (GPU memory). Must be called whenever a group is dropped.

#### `EditorScene(props)`
The component. Keeps refs: `host` (div), `three` (the loaded module, scene, gizmo and a `Map` of drawn groups) and `handlers` (the newest callbacks and shapes). A small effect without dependencies refreshes `handlers` every render, because the three.js listeners are created once and would otherwise see old values.

Effect 1 (runs once, `[]`): async set-up.
- Loads three, `OrbitControls`, `TransformControls` in parallel. If the component was already unmounted (`stopped`) it quits.
- Creates renderer (antialias, pixel ratio capped at 2, clear colour 0x17151f), scene, perspective camera (fov 50), orbit controls (damping on), gizmo, an 80x80 grid just below y=0, a raycaster.
- Gizmo `dragging-changed`: disables orbit while dragging. When the drag ends it reads the object's position, rotation (converted with `toDegrees`) and scale, and builds a `change`. If scale is not 1, the scale is "baked": box `size` is multiplied per axis, `radius` by the larger of x and z (for a sphere also y), `height` by y; then the object scale is reset to 1. It calls `onMoved(id, change)`. Absolute values of scale are used so a mirror does not give negative sizes.
- Click picking: `pointerdown` records the point; `pointerup` picks only if it was the left button, the gizmo did not drag, and the pointer moved 4 px or less. It raycasts against the invisible bodies and calls `onPick(id)` or `onPick(null)` for empty space.
- Calls `onApi({ target, look })`. `target` gives orbit target x, 0, z (rounded). `look` moves the camera to a top view (straight above, with a tiny z offset to avoid a degenerate up vector) or an angled view, at the current distance (at least 5).
- Resize: a `ResizeObserver` sets the renderer size and camera aspect. An animation loop updates orbit and renders.
- Stores state in `three.current`, `setReady(true)`.
- Initial camera: the bounding box of the first shapes decides the target and distance (radius at least 6) so all fit.
- Cleanup (also on unmount): disconnects the observer, stops the loop, detaches and disposes gizmo and orbit, disposes every drawn group, calls `onApi(null)`, disposes the renderer, forces context loss and removes the canvas.
- On any error: `problem` = "The editor couldn't start, WebGL may be off in this browser."

Effect 2 (`[ready, shapes, selected]`): sync scene with shapes. For each shape it computes a `signature` = JSON of kind, size, radius, height, motion, picked. If the signature changed (or the shape is new) it builds a new group, removes and disposes the old one (detaching the gizmo first if it was on it). Then it sets position and rotation (degrees to radians, order "XYZ") every time, so a pure move does not rebuild geometry. Groups of removed shapes are removed and disposed. Finally the gizmo is attached to the picked group or detached.

Effect 3 (`[ready, mode, snapMove, snapTurn]`): sets gizmo mode; space "world" for translate and "local" for rotate and scale; snaps: translation 0.5 m, rotation 15 degrees (PI/12), scale 0.25 (the scale snap follows `snapMove`).

Renders a `div` (`styles.worldScene`) with an error paragraph if needed. Only used by `WorldEditor`.

Edge: the picked shape is rebuilt on selection change (because `picked` is in the signature); the gizmo is re-attached afterwards.

### `worlds/[worldId]/world-scene.tsx` — read-only 3D view of a world file

Client component for locked (exported) worlds. It fetches the file, parses it and draws everything as edge lines.

#### `lineColor`, `movingColor`
Same colours as the editor.

#### `WorldScene({ url, onBodies })`
One effect (`[url, onBodies]`). Loads three, `OrbitControls`, `ConvexGeometry`, fetches `url`. If the response is not ok: "The file of this version couldn't be read." Parses with `readWorld`, calls `onBodies(bodies)` (the viewer counts them). For each body it builds a geometry by type:
- box, sphere, capsule (straight part is `halfHeight * 2`), cylinder;
- convex: points from the flat `points` array into `ConvexGeometry`;
- mesh: `vertices` and `indices` buffers, normals computed;
- heightfield: a `size x size` grid, position x = column * scale x, y = sample * scale y, z = row * scale z, two triangles per cell.
Then edges only (`EdgesGeometry` with threshold 1 degree, so flat diagonals are hidden), colour by `body.motion`, position and quaternion from the body, name in `userData`. A grid is placed under the lowest point; camera is placed from the bounding box. Resize observer and animation loop like the editor. Cleanup disposes everything. Errors give "This world couldn't be drawn."
Callers: `WorldViewer` with `key={shown}` so changing the shown version rebuilds it. Edge: `onBodies` must be stable (the viewer uses `useCallback`), or the effect would re-run every render.

### `worlds/[worldId]/world-editor.tsx` — the editor screen (toolbar, side panel, history, save)

#### `Props` (private)
`gameId`, `worldId`, `name`, `version` (newest; next save is `version+1`), `opened` (`{ version, token }`: the version to start from; a new token reopens), `onSaved`, `onDirty`, `children` (cards under the editor's own cards: templates, versions, delete).

#### `modes`
The three tools with hot keys: Move W, Turn E, Size R.

#### `motions`, `motionHints`
Labels for the segmented control and a sentence per motion (still = wall; dynamic = falls and gets pushed; kinematic = only room code moves it).

#### `saveErrors`
Texts for `worlds_full` (512 MB per game), `world_locked`, `world_not_found`, `rate_limited` (120 saves in an hour), `disk_full` and `game_locked`.

#### `NumberField({ label, value, min, onCommit })`
A text input for a number. Keeps its own text. On blur or Enter, it parses; empty, non-finite or below `min` resets the text to the old value; a changed valid number calls `onCommit` rounded to 3 decimals. Its parent gives it a `key` containing the value so a new value restarts it.

#### `Triple({ label, value, min, onCommit })`
Three `NumberField`s for X, Y, Z. Committing one axis calls `onCommit` with a new vector.

#### `base64(bytes)` (private)
Bytes to base64 in slices of 0x8000 so `String.fromCharCode(...)` does not overflow the stack.

#### `WorldEditor(props)`
State: `shapes`, `selected`, `mode`, `snapMove`, `snapTurn`, `view`, `loadedFor` (token of the loaded version), `dirty`, `saving`, `notice`, `problem`. Refs: `api` (scene API), `history` (`{ steps, at }`), `ids` (next shape id).
- `onApi`: stores the scene API.
- Effect on `dirty`: calls `onDirty`.
- Load effect (deps: game, world, `opened.version`, `opened.token`): if a version is set, GETs `/api/game/world/file?id=&worldId=&version=`, parses with `readWorld`, converts with `fromBody` (unsupported shapes dropped). Failure: "The file of this version couldn't be read." Then it resets the history to that start, clears selection, dirty and problem, and sets `loadedFor`. A `stopped` flag ignores late answers.
- `commit(next)`: history step. It drops steps after the current one, appends, keeps only the last 200, sets shapes, marks dirty, clears notice.
- `travel(by)`: undo (-1) or redo (+1); moves the pointer, sets shapes, drops selection if the shape no longer exists, marks dirty.
- `change(id, patch)`: commit with one shape patched. Also passed to the scene as `onMoved`.
- `add(preset)`: makes a shape at the camera target (or origin), a fresh id, `nextName`, commits and selects it. Note: it does not check `maxObjects` because presets are still.
- `remove()`: deletes the selected shape.
- `duplicate()`: copies the selected shape 1 m along x, new id, name with the trailing number stripped then `nextName`, and a new key if moving. Does nothing if the 256 moving limit would be passed.
- `save()`: ignores if already saving. POSTs `{ gameId, worldId, file }` (base64 of `writeWorld(shapes.map(toBody))`) to `/api/game/worlds/save`. Errors: `invalid_world` shows the server's message; others use `saveErrors`. Success: not dirty, notice "Saved as vN" or "Nothing changed" (when `body.unchanged`), then `onSaved(version)`.
- Keyboard effect: Ctrl/Cmd+S saves (even while typing), and the rest are ignored while typing in an input or textarea: Ctrl+Z undo, Ctrl+Shift+Z or Ctrl+Y redo, Ctrl+D duplicate, Delete/Backspace remove, W/E/R pick tool. The default browser action is cancelled for the combos.
- Before-unload effect: while dirty, asks the browser to confirm leaving.
- `setMotion(motion)`: changes motion; refuses (shows a problem) if making a 257th moving shape; ensures a key (keeps the old one or makes a new one).
- `setKey(key)`: validates with `keyPattern`, checks no other moving shape uses it, then commits.
Rendering: top bar (back link, name, status text "Not saved yet" / notice / "Made here · vN", undo, redo, a button labelled "Save as v(version+1)", disabled while saving, not loaded or not dirty); a tools bar (add presets, tools with keys, snaps "Snap 0.5 m" and "15°", view Perspective / Top); the `EditorScene` (keyed by `opened.token`, so reopening rebuilds the scene) when loaded; a hint when empty. Side panel: problem box; the picked shape card (name, position, rotation, size or radius/height, motion, key, mass for dynamic, a hint with `world:object("key")`, Duplicate, Delete); otherwise a help card; "In this world" list of shapes with counts; then `children`.
Callers: `WorldViewer` only. Traps: mass is clamped to 100000 at commit; the name input commits on blur only if non-empty and changed.

### `worlds/[worldId]/world-viewer.tsx` — loads one world and chooses editor or read-only view

#### `Version`, `Detail` (private types)
`Version`: `version`, `size`, `bodies`, `triangles`, `source` (engine, version, scene) and `createdAt`. `Detail`: a `World` plus `versions` and `templates` (room templates using this world with their `liveVersion`).

#### `shapeNames`
Display names for the legend counts: boxes, spheres, capsules, cylinders, convex hulls, meshes, terrain, moving objects.

#### `WorldViewer({ gameId, worldId })`
State: `world`, `shown` (version being shown), `counts`, `asking` (delete dialog), `problem`, `opened` (version and token for the editor), `dirty`.
- `fetchWorld` (a `useCallback`): GETs `/api/game/world?id=&worldId=`; if not ok, `router.replace` to the list and returns null.
- Mount effect: loads the world; shown and opened version are the newest (or null when version is 0).
- `saved(version)`: after a save, show that version and refetch (the editor keeps its own state).
- `counted(bodies)`: counts bodies per type, "moving" for any body with `motion`. Passed to `WorldScene`.
- `remove()`: POSTs `/api/game/worlds/delete`. `world_in_use` shows which templates use it; other errors give "The world couldn't be deleted." Success goes to the list with `router.push`. The `problem` text is shown in the Delete card.
- Renders nothing until world and `opened` exist.
- `cards`: Templates card (links to rooms, "rooms open with vN", a "Behind" tag when the template's live version is older than the world), Versions card (each version with time; the version on screen gets a tag, "Shown" for locked worlds and "Open" for editable ones; any other version has, for locked worlds, a "Show" button, for editable worlds an "Open" button that opens that version in the editor and is disabled while `dirty`), and a Delete card with a `ConfirmDialog`.
- If the world is not locked: returns `WorldEditor` with `cards` as children. If locked: returns the read-only layout: `WorldScene` for the shown version (or "This world has no shapes yet"), and a side panel with bodies, triangles, size, source scene, and the legend.
Edge: opening an old version and saving it makes it the newest version.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `maxObjects` (shapes.ts) | 256 | Most moving shapes in a world |
| `keyPattern` | `^[A-Za-z0-9_-]{1,64}$` | Valid key of a moving shape |
| History length (`commit`) | 200 steps | Undo depth |
| Snap move | 0.5 m (scale snap 0.25) | Gizmo snapping when on |
| Snap turn | 15 degrees | Gizmo rotation snapping |
| Click tolerance | 4 px | Max pointer movement to count as a click |
| Mass cap | 100000 kg | Max mass typed in |
| Minimums | size 0.01, radius 0.01, height 0.02, mass 0.01 | Number fields reject lower |
| Name length | 64 (world), 128 (shape) | Input `maxLength` |
| Key length | 64 | Input `maxLength` |
| Grid | 80 x 80 | Editor ground grid |
| Pixel ratio | max 2 | Renderer |
| Worlds per game / total bytes | from server (text says 20 and 512 MB) | Limits |

## Things that bite

- The shape `id` exists only in the editor; saving drops it, loading makes new ids.
- Capsule height: the editor stores the whole height, the file stores half of the straight part; `toBody` and `fromBody` must stay mirrors of each other and of the server.
- `fromBody` returns null for convex, mesh and heightfield, so such shapes would vanish on an editable world.
- In `EditorScene` the click body must stay as `children[1]` of the group.
- Listeners made once read the newest props through the `handlers` ref; do not capture props directly in effect 1.
- Gizmo scale is baked into size/radius/height and reset to 1; if you add a kind, update that code.
- Always `dispose` removed groups, or GPU memory leaks.
- `onBodies` must be a stable function for `WorldScene`.
- Keys must be unique among moving shapes, and the room code finds them with `world:object("key")`.
- Ctrl+S works while typing in a field, but the field's uncommitted text is not committed first (it commits on blur).
- `onDirty` and the Open button: you cannot switch version while there are unsaved changes.

## How to change it

1. **Add a new shape kind (for example a cone).** Add the kind to `Kind` in `shapes.ts`; handle it in `toBody` and `fromBody` (and in `WorldShape` in `@/lib/world-file`, and the server); add a preset in `presets`; add a geometry case in `build` and in the bounds code of `EditorScene`; update the scale baking in the gizmo handler; add it to `world-scene.tsx` if the file can have it; update the side card fields in `world-editor.tsx`.
2. **Add a new preset (for example Stairs).** Add an entry to `presets` in `shapes.ts` with a `make(at)` function. The bar shows it automatically.
3. **Change a limit or snap.** Moving-shape limit: `maxObjects` in `shapes.ts`. Snaps: the third effect in `EditorScene`. History depth: `commit` in `world-editor.tsx`.
4. **Add a hot key.** Add to `modes` for a tool, or a branch in the keyboard effect of `WorldEditor`.
5. **Add a new error text.** Create: `problems` in `world-list.tsx`. Save: `saveErrors` in `world-editor.tsx`. Delete: the `remove` function in `world-viewer.tsx`.
