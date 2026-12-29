# frontend-dashboard-game-mail, part 2: the editor of a mail

## What this part is

The screen `/dashboard/games/<gameId>/mail/<templateId>`, in the folder `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail/[templateId]`. The last piece of the address says what is open:

| `<templateId>` | What opens |
|---|---|
| the id of a template | this template |
| `new` | the choice of a start, then an unsaved template |
| `reset`, `verify`, `change` | a mail with a code |

The editor lies over the whole window. In the middle stands the mail, and its texts are typed right there. On the left are the parts to drag into it and three drawers: layers, parameters and settings. Beside the part that is picked stand its components, like in a game engine. The bar on top has the languages, the steps back, the size of the mail, the eye, the test and Save.

A mail is a list of known parts with plain texts. Nobody writes HTML: the server checks every field and writes the HTML, for the eye and for the mail with the same code.

## How it works from start to finish

```
/dashboard/games/G/mail/T            (page.tsx, server component)
   getGame(G) -> not found? redirect /dashboard
   '-- OpenEditor gameId templateId  (client)
         GET /api/game/mail?id=G              -> the account a test goes through
         GET /api/game/mail/templates?id=G    -> the mails with codes, the last lines of the server
         GET /api/game/mail/template?id=G&template=T    only for a saved template
         GET /api/mail/ready?game=G           -> the testers, only when that account is an address from Ansekai
         T = "new": the starters, the one that is pressed is the draft
         '-- Editor  (client)
               typing in a text        -> MailText   \
               dragging a part         -> useCarry    \
               a color, a size, a link -> Inspector    > change(draft => draft)   -> useDraft: now, past, future
               languages, parameters   -> drawers     /
               the eye       -> POST preview       { gameId, language, content }       150 ms after a change
                                -> { subject, html, text } -> framed(html) -> <iframe sandbox="">
               Save          -> POST template/save { gameId, templateId, name, content } -> { template }
                                POST codes/save    { gameId, kinds, content }            a mail with a code
               Send it to me -> save when something changed, then POST test { gameId, accountId, language, templateId or codes, to }
                                -> GET test?id=G&test=N every 700 ms
               a picture, a logo -> pictureOf(file) -> POST image { gameId, data } -> { image }
```

A template whose content changed gets a new version when it is saved. A mail that waits already keeps the version it was written with.

## Files

### `page.tsx`: the server page of the editor

#### `metadata`
Title "Mail template · Ansekai".

#### `Template({ params })` (private async server component)
Awaits `params` for `gameId` and `templateId` and calls `getGame`, without a game it redirects to `/dashboard`. Renders `OpenEditor`, which asks itself whether the template exists.

#### `TemplatePage({ params })` (default export)
Wraps `Template` in `<Suspense fallback={null}>`.

### `open-editor.tsx`: what comes before the editor

#### `type Ready`, `draftOf(name, content)` (private)
`Ready` is everything the editor needs: the page of the server, the account for tests, the testers, the draft (null while no start is picked) and, for a mail with a code, its kind and words. `draftOf` makes a draft of a content.

#### `OpenEditor({ gameId, templateId })`
A client component. State: `ready` (null until loaded) and `error`.

- Load effect: asks for the accounts, the list and, for a saved template, the template, all at the same time. When one of them is refused, or the answer is the one of an older server, a text says so with a way back to Mail. The account for tests is the main one, or the first when there is no main one. When it is an address from Ansekai, `askReady` gives the testers who said yes.
- A mail with a code becomes a draft too: with the languages `en` and `tr`, no subject and no parameters.
- The editor gets `today` when the answer has `fonts`. Without them the server of the game is an older one.
- For `new` it shows "Start with" and the starters as small pictures. The one that is pressed is copied (`structuredClone`) and opens in the editor.

### `draft.ts`: the draft and what changes it

A plain module with one hook. Every function takes a draft and returns another one, nothing is changed in place.

#### `type Entity`, `type Draft`, `type Spot`
`Entity` is a `Part` with a number `key` that stays with it wherever it goes. `Draft` is a `Content` with a `name` and with entities in its rows. `Spot` is a place in the mail: `{ at }` between two rows, or `{ row, column }` beside the parts of a row.

#### `mostBeside`, `mostParts`, `mostSteps`, `pause`, `lastKey`
3 parts in a row, 30 parts in a mail, 100 steps back, 1500 ms for typing that counts as one step, and the last number given as a key.

#### `entity(part)`, `keyed(rows)`, `partsOf(draft)`, `partWith(draft, key)`
Give a part its key, give all parts of some rows theirs, all parts in one list, and the part with a key.

#### `contentOf(draft)`, `designOf(draft)`, `plain`, `onlyIn` (the last two private)
What goes to the server. `contentOf` takes out the keys and the name, and leaves out empty texts and texts in languages the template doesn't have any more. In the draft such a text stays, so an undo brings it back. `designOf` is for a mail with a code: only the two colors, the font and the rows, without any text.

#### `lacks(part, language, first)` and `unwritten(draft, language)`
Whether a text is missing in a language. A text of nothing but parameters and signs, like `{code}`, is the same in all languages and never counts as missing there. `unwritten` asks this for the subject and all parts, the small dots in the editor come from it.

#### `changePart`, `removePart`, `putPart`, `addPart`, `copyPart`, `movePart`
- `changePart(draft, key, change)`: other values for some fields of a part.
- `removePart(draft, key)`: takes a part out, and its row when that is empty then.
- `putPart(draft, part, spot)`: puts a part somewhere, also one that is in the mail already. The place is marked first and the part taken out after, so the numbers of the rows don't move in between.
- `addPart(draft, type, after)`: a fresh part in a row of its own, below the picked one or at the end. Returns the draft and the key.
- `copyPart(draft, key)`: a copy in a row below. Null for the words of a mail with a code and when the mail is full.
- `movePart(draft, key, by)`: one place up or down, for the keys. A part that stands beside others gets a row of its own first.

#### `renameParameter(draft, from, to)` and `inAll` (private)
Gives a parameter another name and writes it into every text and the subject, in all languages, into the addresses of buttons and pictures, and into the QR codes.

#### `freshNames` (private) and `withParameter(draft, key, kind)`
Makes a parameter that is all of an address: it is added to the mail and stands alone in the `url` of the part. For a picture it is of the kind `picture`, is called `picture`, `avatar` or `banner` and has 500 letters at most. For a QR code it is of the kind `text`, is called `code`, `ticket` or `coupon` and has 100 letters at most. Both come with a sample. When these names are taken it is `value_` and a number, and with 20 parameters nothing changes.

#### `useDraft(start)`
The draft with its steps. Returns `draft`, `change(update, group)`, `undo`, `redo`, `canUndo` and `canRedo`. Changes with the same `group` that follow each other within 1500 ms are one step: the letters of a text, or a slider that is dragged. A change that returns the same draft is none.

### `editor.tsx`: the editor

A client component.

#### `type Codes`, `type EditorProps`, `type Note`
`Codes` is the kind and the words of a mail with a code. The props are `gameId`, `start` (the first draft), `id` (empty while the template is new), `codes`, `feet`, `today` (the server of the game knows fonts, QR codes, and addresses and heights of pictures) , `account` (null when the game has none) and `testers` (who may get a test from an address of Ansekai, empty for an account of the owner). `Note` is a text at the bottom, `bad` makes it red.

#### Constants
`sheetBelow` is 1060: in a smaller window the components come up from below. `drawerNames` are the titles of the drawers. `offered` are all types of parts, without `today` the QR code is left out. `offeredForCodes` are only picture, line and space.

#### `hidesViolet(color)`, `isTyping(target)` (private)
Whether the violet of a parameter would be lost on a color, then it takes the color of the letters. Whether the cursor is in a field.

#### `Editor({ gameId, start, id, codes, feet, today, account, testers })`
State: the draft from `useDraft`, `saved` (id and draft as the server has them), `language` (the one that is shown), `picked` (the key of a part), `drawer`, `phone`, `looking` (the eye is open), `picking` (the choice of a tester is open), `real` (the HTML of the server), `note`, `pending` and `leaving` (where to go once it is sure). `dirty` compares what would be sent with what was saved.

Effects:

- The page behind stands still while the editor is open, and everything outside of it is `inert`, so no key gets there.
- With unsaved changes the browser asks before the tab is closed. The Back button of the browser is caught with a step of our own in the history, and a dialog asks "Leave without saving?".
- A note goes after 6 seconds. One that is `bad` stays until the draft is changed, until the next save, test or picture, or until a preview works.
- `place` puts the components beside the picked part, also when the mail is scrolled or the window changes.
- While the eye is open: 150 ms after a change it POSTs `/api/game/mail/preview`. A newer change ends the request before it. A refused draft gives the words for the code as a note, and the last good preview stays.

Functions:

- `add(type)`, `set(key, update, group)`, `remove(key)`, `copy(key)`: the functions of `draft.ts` with the picked part. The words of a mail with a code aren't removed.
- `send(route, body)`: POSTs to `/api/game/mail/<route>` and returns whether it worked and the answer.
- `save(all)`: a template goes to `template/save`, a mail with a code to `codes/save` with its kind, or with all three kinds when `all` is true. Returns the id or null. The first save of a template changes only the address in the browser with `history.replaceState`: a navigation would start the page over, in the middle of a test. A name that is refused opens the settings drawer.
- `test(to)`: saves when something changed, then sends the mail in the shown language with its samples to the email of the owner, or to the tester `to`. It asks every 700 ms, 180 times at most, what became of it. What stops it before it starts has its words in `testErrors`, a refusal later is put into words with `stageText`.
- `putPicture(key, file)`: makes a PNG with `pictureOf`, sends it to `/api/game/mail/image` and puts the id into the part. A picture and the logo of a QR code both come this way.
- `addLanguage(code)`: adds a language and shows it.
- `leave(event, to)`: every link out of the editor asks first when something isn't saved.

Keys:

| Key | What it does |
|---|---|
| Ctrl or Cmd + S | save |
| Ctrl or Cmd + Z, with Shift or Ctrl + Y | undo, redo. A plain field, like the name, keeps the steps of the browser |
| Alt + up or down | moves the picked part |
| Delete, Backspace | removes the picked part, when no text is being typed |
| Ctrl or Cmd + D | copies the picked part, when no text is being typed |
| Escape | from the components back to the part, then out of the text, then nothing is picked, then the drawer closes |

What it renders:

1. The bar: back, the name (opens the settings), the languages as tabs, or as a `Select` from five on, "Add a language", undo, redo, computer or phone, the eye, "Send it to me" and "Save". With more than one tester the button says "Send a test" and opens `PickTester`. Without an account a link "Connect an address" leads to the settings of the game. A dot stands at a language that misses texts.
2. The dock on the left with the parts and the buttons of the drawers, and the open drawer beside it. A mail with a code has no parameters.
3. The mail: the subject, the card with its rows, and below a template the last lines of the server in the shown language. The words of a mail with a code are plain text, all others are a `MailText`. The picked part has a small bar: a grip to drag it, copy and delete. For keys there is a button that leads to the components.
4. While the eye is open the frame with the mail of the server stands there in place of all that.
5. The components, the part that is carried, the note, the choice of a tester and the dialog before leaving.

### `mail-text.tsx`: a text typed in the mail

#### `MailTextProps`, `Menu`, `isName`
The props are `label`, `value`, `parameters`, `placeholder` (the text of the first language), `most` (letters), `lines` (Enter starts a new line), `onChange`, `onFull` (something didn't fit) and `register` (gives the editor a way to put a parameter into this text). `Menu` is where the list of parameters stands, `isName` is the form of a name.

#### `token(name)`, `nodesOf(text, names)`, `read(node)` (private)
A parameter is one piece in the text: a violet `<span>` that can't be typed into. `nodesOf` makes the nodes of a text, `read` makes the text of the nodes, with `{name}` for each piece. Only nodes are made and never HTML, so whatever somebody types or pastes is a text.

#### `rangeIn(node)`, `setCursor(node, letters)`, `changedUntil(before, after)` (private)
Where the cursor is, putting it behind so many letters, and where a text changed. After an undo the cursor goes there.

#### `MailText(props)`
A `contenteditable` box that takes plain text only. The browser owns what is in it while somebody types. It is written anew only when the draft says something else, like after an undo.

- `{` opens the list of parameters at the cursor. The arrows, Enter or Tab and Escape work in it.
- Copy and cut put the parameters into the clipboard in braces, so they come back as pieces when they are pasted, also from a translator. Paste takes plain text, and in a text of one line the line breaks become spaces.
- What makes the text longer than `most` isn't taken, and `onFull` says so.
- Enter that ends a word of Japanese or Chinese isn't taken as Enter.

### `use-carry.ts`: dragging a part

#### `type Carried`, `type Line`, `type Carry`, `starts`, `near`, `thick`
What is carried (a type, and a key when it is in the mail already), the line that shows where it would go, both together with the place of the hand. The hand has to move 5 points before a press is a drag. 60 points around the mail still count. The line is 4 points thick.

#### `aim(mail, rows, x, y, key)` (private)
The place under the hand. At the left or right side of a part it is beside this part, at most 90 points or 24 % of its width. Everywhere else it is between two rows, above or below the middle of the row. A row with three other parts takes no more. In a mail from right to left the sides are the other way round.

#### `useCarry(mail, rows, onDrop, onClick)`
Listens on the window while a part is carried and returns `carry` (null, or what is carried and where) and `start`. A press that doesn't move is a click: a part of the dock is added then. Escape puts everything back.

### `inspector.tsx`: the components of a part

#### `roleNames`, `readable` (private)
What the words of a mail with a code are called, and 3: below this contrast a color picker says "Hard to read, make it darker or lighter". For the squares and corners of a QR code it says "Too close to what is behind it for a camera, make it darker", also when they are lighter than what is behind them.

#### `Inspector({ draft, part, language, pending, codes, today, onChange, onInsert, onParameter, onPicture })`
A head with the name of the part and whether it is written in the shown language, then the components its type has:

| Component | Parts | Fields |
|---|---|---|
| Text | heading, text, button, code box | font, size, color, the parameters as buttons |
| Link | button | the address |
| Box | button, code box | fill, corners, full width |
| Picture | picture | a file ("In the mail") or an address ("From a URL"), a text for who can't see it, width, a height of its own, corners. In a mail with a code only a file, and no text |
| What it holds | QR code | a link or a code, with the parameters as buttons |
| Shapes | QR code | squares, corners |
| Logo | QR code | the file, and a button that takes it out |
| Colors | QR code | squares, corners, behind |
| Box | QR code | width, rounding |
| Line | line | color, thickness |
| Space | space | height |
| Position | all but space | align (not for a line), space above and below |

The words of a mail with a code have a line that says that they are ours. The color pickers offer the colors the mail has already, 14 at most. Without `today` the fonts, the choice between file and URL and the height of a picture aren't there.

- **Address of a picture or a QR code.** Below the field stand the parameters that fit: `link` and `picture` for a picture, `text` and `link` for a QR code. A `link` goes to the end of the address, any other one becomes all of it. The last button ("From your code", "A code from your code") calls `onParameter`: the editor makes a parameter with `withParameter` and opens the drawer of the parameters.
- **Height of a picture.** "Own height" starts with 200 points and goes from 20 to 600. The server cuts a picture that travels in the mail, its middle fills the shape. A picture from a URL is cut by the mail app, and some press it together instead. A picture that has the shape already looks right everywhere.
- **Length of a QR code.** Above 90 letters, counted with the samples, a hint says that the squares get small.

#### `sample`, `dotIn`, `dotShapes`, `eyeShapes`, `Shapes` (private)
The shapes of a QR code as a row of small pictures to pick from. They are drawn with `dotsPath` and `eyePath` of `../qr-picture.tsx`, so a button shows what the code gets.

#### `FontSelect({ value, fallback, onChange })`
A `Select` with the fonts of `../fonts.ts`, each name written in its own font. The first choice is `fallback` and stands for no font: "Of the mail" for a part, "Mono" for a code box, "System" for the whole mail.

#### `Component`, `Field`, `Toggle`, `Slider` (the last one private)
A block that opens and closes, a label with its input, a switch, and a slider with its number behind it. The drawers use `FontSelect`, `Field` and `Toggle` too.

### `drawers.tsx`: layers, parameters and settings

#### `Layers({ draft, language, words, picked, onPick })`
All parts from the top down, also the ones that are hard to hit like a small space. Parts of one row stand together as "Side by side". A QR code has what it holds as its name. A dot marks a part that isn't written in every language.

#### `Parameters({ draft, today, onChange })` and `ParameterName` (private)
The parameters with their name, where the value comes from (`kindNames`) and a sample. A new one is a text of the code with 2000 letters at most. `ParameterName` counts once the field is left, because the name goes into every text that has it. A name that is taken or has a wrong form is dropped.

The sample of an "Address of a picture" is a whole `https` address. It says where the pictures lie: code can send any picture from the host of the sample and none from elsewhere. Picking this kind sets `most` to 500, and it isn't offered without `today`.

#### `LanguagePicker({ draft, label, className, onAdd })`
A `Select` with the languages the template doesn't have.

#### `Settings({ draft, today, onChange, onAdd })`
What holds for the whole template:

- Its name for code and Kumi. It takes small letters, digits and dashes, any other sign becomes a dash while typing.
- Its languages. One of them is the first: it has to have all texts, and it stands in for a text another one lacks. "Make it the first" changes that, the cross takes a language out.
- "When the language isn't in here": send the mail in the first language, or don't send it. In the second case code gets `no_language`, and a switch decides whether a warning is written to the logs. A close language counts as the same one, a template with `pt-BR` also answers for `pt`.
- The font and the two colors, see `WholeMail`.

A mail with a code has a short drawer in place of this: the font, the colors, and "Use this look for all three", which saves the draft for all three mails with codes.

#### `WholeMail({ draft, today, onChange })`
The font of the mail (only with `today`), the background and the card behind the parts, the two colors with the `ColorPicker` of the site.

### `icons.tsx`: the icons

#### `paths` (private), `IconName`, `Icon({ name, size })`
Line icons on a grid of 24, one for each type of part and one for each button. They take the color of the text around them.

### `editor.module.css`: the styles of the editor

Imported as `own`. Groups: the bar (`top`, `languageBar`, `segments`, `save`, `quiet`, `look`), the dock and the drawers (`side`, `dock`, `drawer`, `layers`, `parameters`, `languages`, `options`), the mail (`stage`, `subject`, `sheet`, `row`, `part`, `words`, `token`, `bar`, `line`, `foot`, `real`), the components (`inspector`, `head`, `component`, `field`, `slider`, `toggle`, `chips`, `source`, `shapes`), what floats (`menu`, `ghost`, `note`) and the screen before the editor (`gate`, `starters`). Between 1060 and 1400 points the mail moves aside for an open drawer and for the components. Below 1060 points the dock lies at the bottom, the components come up from there, and only one of components and drawer is open. With less motion wanted nothing slides.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `mostBeside` / `mostParts` | 3 / 30 | parts in a row and in a mail |
| `mostSteps` / `pause` | 100 / 1500 ms | steps back, and what counts as one of them |
| preview | 150 ms | wait after a change while the eye is open |
| test | 180 questions, 700 ms apart | how long the editor watches |
| note | 6 seconds | how long a good one stays |
| name | at most 40 signs, small letters, digits and dashes | the server refuses a name that begins with a dash |
| subject, heading | at most 150 letters | in each language |
| text / label of a button / code box | at most 5000 / 60 / 100 letters | in each language |
| text of a picture | at most 150 letters | may be empty |
| address of a button | at most 500 letters, `https` | only parameters of the kind `link`, behind the domain |
| address of a picture | at most 500 letters, `https` | like the one of a button, or a single parameter of the kind `picture` |
| a QR code | at most 200 letters with the values in it | an `https` link with parameters of the kind `link`, or letters, digits, spaces, `-` and `_` with parameters of the kinds `text` and `link` |
| QR codes of a mail | 3 | `too_many_qrs`, the server checks it |
| size of letters, corners | 11 to 44, 0 to 40 | points |
| space above and below | 0 to 80 | points |
| line / space / picture / QR code | 1 to 12 / 4 to 120 points / 10 to 100 % / 20 to 100 % | thickness, height, width, width |
| own height of a picture | 20 to 600 points | the server takes less than 20 too |
| languages | 20 | the server checks it |
| all texts | 64 KB in one language, 160 KB in all | the server checks it, `mail_too_large` |
| parameters | 20, a name of at most 40 signs | small letters, digits and `_`, a letter first |
| values of a new parameter | at most 2000 letters | `most`, the values of one mail are 16 KB together |
| pictures of a mail | 3 in at most 10 places, together 300 KB | the server checks it. Logos count as pictures, pictures from a URL only as places |
| height of a picture | 1000 points as it is drawn | `image_too_tall`, the server checks it |
| the HTML of a mail | 95 KB | `mail_too_large`, mail apps hide the end of a longer one |
| `readable` | contrast 3 | the editor warns below it |
| colors of a QR code | contrast 3, and darker than what is behind | `hard_to_scan`, the server refuses anything else |
| words of a mail with a code | contrast 2.5 | `hard_to_read`, the server refuses less |
| pictures and spaces of a mail with a code | 700 points together | `words_too_far`, the server checks it |

## Things that bite

- `contentOf` and `designOf` must take out everything the server doesn't know. A field it has no name for makes the whole mail invalid.
- Parts use their `key` and not their index, also in the group of a change. With the index the cursor would jump to another part after a move.
- Give every change that comes in many small pieces a `group`. Without one each letter and each pixel of a slider is a step of its own.
- Texts are only written into a `MailText` when they differ from what is in it. Whoever writes them at every render loses the cursor and breaks the typing of Japanese and Chinese.
- `save` returns null when it was refused, and `test` stops there. A test always sends what is saved, never a draft.
- A text that is empty in another language isn't an error. The first language stands there in the mail, and a dot in the editor says so.
- A language that is taken out keeps its texts in the draft until the editor closes. They aren't saved.
- The kind of a parameter decides what its value may do. A `player` value can't become a link and can't stand in a QR code. Only a `link` value can stand in an address, behind the domain. A `picture` value is all of the address of a picture. A wrong kind is `invalid_url`, `invalid_picture_url` or `invalid_qr`.
- The values of code are checked too. A picture from another host than the sample, or a value that makes a QR code something else than a link or a code, gives code `bad_param`, and no mail goes out.
- A parameter that is removed stays in the texts as `{name}` and goes out like that. In an address or a QR code the server refuses it.
- "From a URL" with an empty field is `invalid_picture_url`. A picture has an `image` or a `url`, so the switch takes the other one away.
- A mail app may ask the player before it loads a picture from a URL. What has to be seen at once belongs in the mail.
- Whoever can't scan a QR code reads what it holds: it is the text of the picture and stands in the plain text of the mail.
- A mail with a code needs all five words, each of them once. The code stands in a code box, the others in a heading or a text.
- A picture that was picked and never saved with a mail is removed by the server after a day.
- Renaming a template breaks code that sends the old name, it gets `unknown_template` from then on.
- The last lines below a template (why it came, and the two links to turn mails off) are written by the server and can't be taken out here. They exist in 15 languages, all others get English.

## How to change it

1. **Add a type of part.** `PartType`, `partNames`, `fresh` and, with words, `hasWords` and `mostLetters` in `../templates.ts`. Draw it in `boxOf` in `../mail-view.tsx`, give it an icon and its component in `inspector.tsx`. On the server `Part::Type` in `backend/include/ansekai/game_mail/template.hpp`, an entry in `kinds` in `template.cpp` and a case in `cell` in `page.cpp`.
2. **Add a look to a part.** A field in `Part` and in `fresh`, a slider or a color in `inspector.tsx`, `boxOf` or `placeOf`. On the server the field in `Part`, its `Number` or color in `kinds`, and `page.cpp`.
3. **Add a kind of parameter.** `ParameterKind` and `kindNames` in `../templates.ts`, and `ParameterKind` and `kKinds` on the server, with a rule for where its value may stand. When it may stand in an address or a QR code, add it to the kinds in the calls of `address` in `inspector.tsx` too.
4. **Add a shape of a QR code.** `QrDots` or `QrEyes` and its path in `../qr-picture.tsx`, and `dotShapes` or `eyeShapes` in `inspector.tsx`. On the server `kQrDots` or `kQrEyes` in `backend/include/ansekai/game_mail/qr.hpp`, and `qr_picture.cpp`.
5. **Change a limit.** `mostLetters`, the numbers in `inspector.tsx` or the constants of `draft.ts`, and the constant at the top of `template.cpp` or `templates.cpp`. The words for it are in `templateErrors`.
6. **Add a drawer.** A name in `DrawerName` and `drawerNames`, a component in `drawers.tsx`, an icon, and its line in the dock.
7. **Add a key.** One branch in `keys.current` in `editor.tsx`. Think of typing, of the dialogs and of keyboards with other letters.
8. **Change what the frame may do.** Only `guard` in `../templates.ts` and the `sandbox` of the frame. The frame loads pictures over `https`, keep everything else closed.
