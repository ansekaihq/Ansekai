# frontend-jams — part 1

## Strips

#### `Strips({ strips, small })` in `components/jams/strips.tsx`
One strip for each entry: its scene, the name and a line for the closed one, a `sheet` for the open one, and where its link leads. `open` is the index of the open one, the first at the start. A mouse opens a strip by pointing and the keyboard by focus, both follow the link with a click or Enter. A finger can't point first: its first tap on a closed strip only opens it, the next one leads to the page.

The link has one `aria-label` with the name, what it gives and the end. The pictures and words inside are hidden from a screen reader, so nothing is read twice.

`small` makes them lower, for the page Plan. In `strips.module.css` the open strip has `flex-grow: 3.4`. The white sheet is as wide as it will be at the end from the first moment on (`100cqw` and `--count`), so its lines don't break anew while it opens. Below 820 px the strips lie on top of each other and grow in height.

## The strips on the landing

#### `JamCards({ jams, words, language })`
Gets what `fetchShownJams` read and fills the strips: logo, name, the line about it, the limits above the free plan and the game more, and its end. Each leads to the page of its jam.

The section stands in `src/app/page.tsx` right after the three steps. It is there only when the admin left it on in the landing editor and at least one jam is shown.

## The page of a jam

#### `JamStory({ params, searchParams })`
`/jam/<name>`: picture, logo, name, what it gives beside what the free plan has, how to join and until when. It also says how many people joined through this server (`members`), a number and never who. All words lie on a white sheet in front of the picture, so they read on any picture. A code in the address goes along to the sign up, and the last step says that a new account is in the jam right away then. `--accent` is the `deep` color of the scene.

#### `generateMetadata`
Title and preview picture of the jam. With a code in the address the page asks not to be listed by search engines.

A name that no jam has gets a 404 from `src/proxy.ts`, because the page is on its way before it knows its jam.

## Pictures

#### `jamScenes`, `sceneOf(jam)`, `scenePicture(scene, size)`
Twenty places in `public/jams/`. Each comes as `<id>.webp` (2400 px), `-small` (1280 px) and `-tall` (900 x 1200, its middle part). `sceneOf` takes the one the admin picked. A jam without one gets one by the letters of its name, always the same.

A new place: the three files, a line in `jamScenes` and one in `public/jams/CREDITS.md`. `deep` carries white text and is text on white, so its contrast to white must be at least 4.5.

## Game jams in the panel

#### `GameJams({ searchParams })` in `app/dashboard/jams/page.tsx`
Reads the jams and the plan of the account. `?jam=` opens one, `?code=` fills the field in.

#### `JamsView`, `Screen`, `Stage`, `Joined`
One jam on the stage: its picture, its name, what it gives in numbers, and a band with the one thing to do. That is joining, or for who is in, the way to the games. The other jams are pictures below, a press brings one to the stage and the focus goes to its name. `bring` does that in a view transition: the picture grows out of its card, the one before goes back into its own, and the words follow. The rules for it are at the end of `app/globals.css`, the names stand in the page itself because the styles of a module get names of their own. A browser without it, or somebody who asked for less motion, sees the change at once. `first` picks the one to start with: a jam the account is in, or one it can join. Games are neither made nor assigned here.

#### `JamJoin`
The way in for an account that isn't in yet: the code of the jam, which its link brings along, and one button. Who made its account with the link is in already and never sees it, the stage says "You are in". `ask.ts` sends it and turns an error into a sentence.

## Which jam a game is for

#### `JamChoice({ name, label, places, none, value, onPick })`
Radio buttons with the picture of each jam and what a game has there, and **No jam** for the plan. A plan without room can't be picked.

`games-panel.tsx` shows it in the window for a new game while a jam of the account holds no game (`user.jamPlaces`), and starts with the first of them. The game goes along as `jam`.

#### `GameJam` in `settings/game-jam.tsx`
The tab **Game jam** in the settings of a game, only for who is in a running jam. Nothing changes before **Save**, because a lower limit stops loops at once. A line says until when the limits hold and which game leaves the place. `POST /api/jams/game` answers `game_limit` when the plan has no room for the game that would have to go back.

## The jams on the page Plan

#### `PlanJams({ custom, current })`
Small strips below the plans while `user.custom` is there, one for each jam under its own name: what it gives above the plan, its end, and the game it is for. It leads to that game, or to the games while there is none. The home of the panel shows the name of the jam as the plan, or how many there are.

## The page of the admin

#### `Jams({ words, language })`
The list with the running and the past jams, and one opened with `JamDetails`.

#### `JamEditor({ jam, free, ask, words, onSaved, onClose })`
The drawer. **Look up** reads name and end from a page on itch.io. When itch.io keeps the server off its pages, it guesses the name from the address and says what to type. The logo is made small in the browser (`smallLogo`, at most 640 x 320, WebP) and sent after the jam was saved, because a new jam has no id before. The scene is picked from small pictures. **On the landing** is the switch `shown`.

#### `JamDetails`
Link with the code, a mail for the host to copy (`hostMail`), a new code, who is in, taking out and letting in again, gifts, delete.

#### `JamGive({ jam, person, balance, ask, words, onGiven, onFailed, onClose })` in `jam-give.tsx`
The dialog behind **Give a gift** beside the list and **Gift** in a row. A plan and its months or dollars, and for the whole jam also who gets it and when. Balance is only offered while payments are on. After a failure the list is read again too: the gift may be there although its answer got lost.

#### `useJamGifts(jam, ask)`, `JamGifts` in `jam-gifts.tsx`
The gifts of the jam in a card of its own, which isn't there without any: what, for whom, how far it is, how many got it and were skipped. While one is going out the list is read again every 3 seconds. One that hasn't begun has a button to cancel it.

#### `jamServer(admin, words, language)` in `jam-tools.ts`
Returns `ask(path, send)`. `admin` is `useAdmin()` ([the gate of the admin side](../frontend-app-admin/part-3.md#admin-callstsx--every-change-of-the-admin-side)): without `send` it reads, a `Blob` goes as an image, everything else as JSON. Saving, deleting and a gift ask for the codes; when the admin closes that question the text of the answer is empty.

## lib/jams.ts

Types of the answers, `slugShape` and `codeShape` (the server has the same), `jamPage` and `jamScreen` (addresses), `gains` (limits above the plan), `placeText` (a place in one line), `jamNames`, `endText`.

`src/lib/return-to.ts` lets a sign in come back to `/jam/<name>` and `/dashboard/jams` with a clean name and code, nothing else. `invitation` reads the jam and its code out of such an address for the sign up.

## Things that bite

- The server takes six jams for the landing. A seventh shown one isn't there, the newest open ones come first.
- The logo address changes with every new logo and is kept by browsers for a year. Always use the address of the answer.
- Text on a picture needs the `deep` color behind it. Words that matter belong on a sheet.
