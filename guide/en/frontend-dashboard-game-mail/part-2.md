# frontend-dashboard-game-mail, part 2: the designer of a template

## What this part is

The screen `/dashboard/games/<gameId>/mail/<templateId>`, in the folder `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail/[templateId]`. Here a mail is put together. On the left stand its name, subject, parts, parameters and colors, on the right the mail as a player gets it, for a computer or a phone. With `new` as the id the screen starts an unsaved template.

A template is a list of known parts with plain texts. Nobody writes HTML: the server checks every field and writes the HTML, for the preview and for the mail with the same code.

## How it works from start to finish

```
/dashboard/games/G/mail/T            (page.tsx, server component)
   getGame(G) -> not found? redirect /dashboard
   '-- Designer gameId templateId    (client)
         T = "new": the first starter is the draft
         else GET /api/game/mail/template?id=G&template=T -> { template }
         GET /api/game/mail?id=G    -> the addresses, for the test
         typing -> draft -> 350 ms without typing
                -> POST /api/game/mail/preview { gameId, content } -> { subject, html }
                   ok: the frame shows it ; refused: the words for the code stand above the frame
         Save   -> POST /api/game/mail/template/save { gameId, templateId, name, content } -> { template }
         Send it to me -> save, then POST /api/game/mail/test { gameId, accountId, templateId, language }
                       -> GET /api/game/mail/test?id=G&test=N every 700 ms
         a picture -> POST /api/game/mail/image { gameId, data } -> { image }
```

A template whose content changed gets a new version when it is saved. A mail that waits already keeps the version it was written with.

## Files

### `page.tsx`: the server page of the designer

#### `metadata`
Title "Mail template · Ansekai".

#### `Template({ params })` (private async server component)
Awaits `params` for `gameId` and `templateId` and calls `getGame`, without a game it redirects to `/dashboard`. Renders a link back to the Mail page and `Designer`. Whether the template exists is asked by the designer itself.

#### `TemplatePage({ params })` (default export)
Wraps `Template` in `<Suspense fallback={null}>`.

### `designer.tsx`: the designer

A client component.

#### `type Shown`, `type Keyed`, `type Draft` (private)
`Shown` is what the preview shows: `subject` and `html`. `Keyed` adds a number `key` to a part or a parameter. `Draft` is a `Content` whose parts and parameters are keyed, so a row keeps its input while others move around it.

#### `typesOfParts`, `previewAfter`, `lastKey`
The types of parts in the order of `partNames`, 350 ms without typing before the preview is asked for, and the last number given as a key.

#### `keyed(item)`, `draftOf(content)`, `contentOf(draft)`
`keyed` gives an item the next key. `draftOf` turns a template into a draft. `contentOf` takes the keys out again, this is what goes to the server.

#### `Designer({ gameId, templateId })`
State: `saved` (the template as the server has it, null for a new one), `name`, `draft` (null until loaded), `accounts`, `shown`, `wrong` (what the preview says about the draft), `error`, `note`, `pending`, `phone` (`desk` or `phone`). The ref `field` is the text input that had the cursor last, a parameter that is pressed goes in there.

- Load effect: asks for the addresses of the game and, unless the template is new, for the template. One that is gone, or a server that doesn't answer, gives a text in place of the designer.
- Preview effect: 350 ms after the last change of the draft it POSTs `/api/game/mail/preview`. A newer change ends the request before it. When the server refuses the draft, `wrong` has the words for it and the last good preview stays.
- `set(change)`, `setPart(key, change)`, `setParameter(key, change)`: change the draft, one part or one parameter. `set` also takes the note away.
- `move(index, by)`: takes a part out and puts it in again one place higher or lower.
- `insert(parameter)`: puts `{name}` where the cursor was last. It goes through `document.execCommand("insertText")`, so undo of the browser works. Without a field that was used it asks to click into a text first.
- `save()`: POSTs name and content, returns the id or null. The first save of a new template changes only the address in the browser with `history.replaceState`: a navigation would start the page over, in the middle of a test. The note says that mails that wait keep their version.
- `test()`: takes the main address, or the first one, saves the template, and sends it with its samples to the email of the owner. Then it asks every 700 ms, 180 times at most, what became of it. A refusal is put into words with `stageText`. When it takes longer the note says that it is still on its way.
- `pick(key, file)`: makes a PNG with `pictureOf`, sends it to `/api/game/mail/image` and puts the id into the part.
- `remember(event)`: keeps the input that got the focus in `field`.
- `chips`: the parameters that have a name.

What it renders on the left:

1. The starters, only for a template that was never saved. Pressing one replaces name and draft.
2. Name and subject. The name takes small letters, digits and dashes, any other sign becomes a dash while typing. Below them stand the parameters as buttons; `onMouseDown` keeps the cursor in the text.
3. Content: every part with its name, buttons to move it up and down and to remove it, and its fields. A text has a big field, heading, button and code box a small one, a button also its address, a picture a file button and a text for who can't see it. A line and a space have none. "Add" has a button for each type.
4. Parameters: name, where the value comes from (`Select` with `kindNames`) and a sample. A new one is a text of the code with 2000 letters at most.
5. Look: the color of the buttons, the background, and the language of the last lines.

On the right: the switch between computer and phone, "Send it to me" (off without an address), "Save", one line for errors and notes, and the subject above an `<iframe>` with the mail.

#### `Icon({ path })` (private)
A small line icon for the arrows and the crosses.

### `designer.module.css`: the styles of the designer

Imported as `own`. `designer` is the grid of two columns, `side` stays in view while the editor scrolls. `starters`, `chips`, `addRow`, `parts`, `partHead`, `parameters` and `look` belong to the editor, `bar`, `note`, `problem`, `window` and `subject` to the preview. `window` gets narrow for the phone. Below `68rem` the preview stands under the editor. With less motion wanted the width changes at once.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `previewAfter` | 350 ms | wait without typing |
| test | 180 questions, 700 ms apart | how long the page watches |
| name | at most 40 signs, small letters, digits and dashes | the server refuses a name that begins with a dash |
| subject, heading | at most 150 letters | |
| text part | at most 5000 letters | |
| label of a button | at most 60 letters | |
| address of a button | at most 500 letters, `https` | only parameters of the kind `link`, behind the domain |
| code box | at most 100 letters | |
| text of a picture | at most 150 letters | |
| parts | 30 | |
| parameters | 20, a name of at most 40 signs | small letters, digits and `_`, a letter first |
| values of a new parameter | at most 2000 letters | `most`, the values of one mail are 16 KB together |
| pictures of a mail | 3, together 300 KB | the server checks it |
| templates of a game | 50 | the server checks it |
| the HTML of a mail | 95 KB | `mail_too_large`, mail apps hide the end of a longer one |

## Things that bite

- `contentOf` must take out everything the server doesn't know. A field it has no name for makes the whole template invalid.
- The parts and parameters use `key` numbers and not their index. With the index the cursor would jump to another part after a move.
- Pressing a starter throws away what was typed. The buttons are gone after the first save.
- `save` returns null when it was refused, and `test` stops there. A test always sends what is saved, never a draft.
- The kind of a parameter decides what its value may do. A `player` value can't become a link, only a `link` value can stand in the address of a button, and a wrong kind there is `invalid_url`.
- A picture that was picked and never saved with a template is removed by the server after a day.
- Renaming a template breaks code that sends the old name, it gets `unknown_template` from then on.
- The last lines below the mail (why it came, and the two links to turn mails off) are written by the server and can't be taken out here.

## How to change it

1. **Add a type of part.** Add it to `PartType` and `partNames` in `../templates.ts`, add its fields in the list of parts here, then on the server `Part::Type` in `backend/include/ansekai/game_mail/template.hpp` and `kTypes`, `read_template` and `write_template` in `backend/src/game_mail/template.cpp`.
2. **Add a kind of parameter.** `ParameterKind` and `kindNames` in `../templates.ts`, and `ParameterKind` and `kKinds` on the server, with a rule for where its value may stand.
3. **Change a limit.** The `maxLength` or the count here, and the constant at the top of `template.cpp`. The words for it are in `templateErrors`.
4. **Add a language for the last lines.** An option in the `Segmented` here and in `Content["language"]`, and the texts in `write_template`.
5. **Change what the frame may do.** Only `guard` in `../templates.ts` and the `sandbox` of the frame. Keep both closed.
