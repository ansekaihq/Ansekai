-- Mail: templates in many languages, the new editor, the mails with codes as templates, and the addresses in the settings of a game
UPDATE docs SET body = replace(body, $old$You connect a mail account you already have, design the mails on the **Mail** page of the game, and your code or [Kumi](kumi) sends them by their name.$old$,
$new$You connect a mail account you already have in the **Settings** of the game, design the mails on its **Mail** page, and your code or [Kumi](kumi) sends them by their name and in the language of the player.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$**Connect an address** on the Mail page takes what your provider calls SMTP:$old$,
$new$**Settings** of the game, tab **Mail**, **Connect an address** takes what your provider calls SMTP:$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$Only the owner of the game reaches this page, no deploy key and no connected app does.$old$,
$new$Only the owner of the game gets there, no deploy key and no connected app does.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$**New template** opens the designer. A mail is made of parts, you put them in order and never write HTML:

| Part | What it is |
| --- | --- |
| Heading, Text | Words, 150 letters for a heading and 5000 for a text |
| Button | Up to 60 letters and an `https` address |
| Code box | Something to copy, like a gift code, up to 100 letters |
| Picture | Any picture your browser can read, the panel makes it small. It travels inside the mail, a mail app loads nothing from anywhere |
| Line, Space | Something between the others |

$old$,
$new$**New template** opens the editor. The mail stands in the middle as a player gets it, and you type right into it. Drag a part from the bar on the left to its place: between two others, or to the side of one to put them beside each other, up to three in a row. You never write HTML:

| Part | What it is |
| --- | --- |
| Heading, Text | Words, 150 letters for a heading and 5000 for a text |
| Button | Up to 60 letters and an `https` address |
| Code box | Something to copy, like a gift code, up to 100 letters |
| Picture | Any picture your browser can read, the panel makes it small. It travels inside the mail, a mail app loads nothing from anywhere |
| Line, Space | Something between the others |

A click on a part opens its components beside it: size and color of its letters, its box, its link, where it stands and how much space is around it. **Layers** lists all parts, and `Alt` with the arrow keys moves the picked one. Mail apps know no free places on a page, so a part stands in a row, at the left, the middle or the right of it.

$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$`{code}` in the subject or in any text of the mail is filled in when your code sends it. Each parameter$old$,
$new$**Parameters** in the bar on the left lists them. `{code}` in the subject or in any text of the mail is filled in when your code sends it, type `{` to pick one. Each parameter$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$The sample beside it is only for the preview and the test.$old$,
$new$The sample beside it is only for the preview and the test. A new name goes into every text that has the old one.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$### Look and preview

**Look** has the color of the buttons, the background and the language of the last lines, English or Turkish. The preview is written by the server with the code that writes the mail, so it is the mail as a player gets it, on a computer or a phone. **Send it to me** saves the template and sends it to you from the main address, with the samples.

Every save counts at once for the next mail. Mails that wait keep the version they were written with, and mails that wait for a template you delete don't go out.

**Mails with codes** gives the mails with codes your color and your logo. Their words are the same in every game, in English or Turkish.

$old$,
$new$### Languages

One design has the texts of up to 20 languages. Add one with the plus at the top and type the texts again, an orange dot marks a language with a text that is missing. A missing text stands in the mail in the first language, so a mail never has a hole.

Your code picks the language with every mail, `tr` or `pt-BR`. When the template has only one that is close to it, like `tr` for `tr-TR`, the mail goes out in that. Without a language it is the first one. **Settings** in the editor says what happens with one the template doesn't have:

| Choice | What happens |
| --- | --- |
| Send it in the first language | The player gets the mail in the first language of the template |
| Don't send it | The call gives `no_language`. The logs warn, and **Write a warning to the logs** turns that off |

What stands below a mail is written by the server in the language of the mail, in English when it has no words in it.

### Preview and test

The eye at the top shows the mail as the server writes it, with your samples, on a computer or a phone. **Send it to me** saves the template and sends it to you from the main address, in the language you look at.

Every save counts at once for the next mail. Mails that wait keep the version and the language they were written with, and mails that wait for a template you delete don't go out.

### Mails with codes

**Password reset**, **Email check** and **New email** stand on the Mail page as templates of their own. Their words are the same in every game, in English or Turkish, so players can trust them, and none can be left out or be too pale to read. The look is yours: colors, sizes, places, and pictures, lines and spaces between the words. **Use this look for all three** in their settings saves it for all of them. They take no parameters, these mails go to addresses nobody proved yet.

$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$    template = "gift-code",
    params = { player = ansekai.data.get(event.player, "name") or "you", code = "WELCOME" },$old$,
$new$    template = "gift-code",
    language = ansekai.data.get(event.player, "language"),
    params = { player = ansekai.data.get(event.player, "name") or "you", code = "WELCOME" },$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$| `params` | A value for every parameter$old$,
$new$| `language` | The language of the mail, like `tr`. The first one of the template without it |
| `params` | A value for every parameter$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$| `false`, `missing_param` |$old$,
$new$| `false`, `no_language` | The template doesn't have the language, and its settings say to send none then |
| `false`, `missing_param` |$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$Pick the **Template** and it gets an input for each of its parameters, pick **From** or leave it on **The one for codes**, and wire the player.$old$,
$new$Pick the **Template** and it gets an input for each of its parameters, pick **From** or leave it on **The one for codes**, and wire the player. **Language** lists the languages of the template, or takes one from a wire, like the language you keep for the player.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$The list of templates shows how many players turned one off.$old$,
$new$The Mail page shows how many players turned a template off.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$| A template | 30 parts, 20 parameters, 3 pictures with 300 KB together, a subject of 150 letters |$old$,
$new$| A template | 30 parts, 3 beside each other, 20 languages, 20 parameters, 3 pictures with 300 KB together, a subject of 150 letters |$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$The page shows what the server said last.$old$,
$new$The Mail page says so, and the settings show what the server said last.$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, 'With an address on the Mail page of the game, players get codes by mail:', 'With a mail address connected in the settings of the game, players get codes by mail:') WHERE slug = 'authentication';
UPDATE docs SET body = replace(body, '| `mail_off` | The game has no address on its [Mail](mail) page that can send codes |', '| `mail_off` | The game has no [mail address](mail#connect-an-address) in its settings that can send codes |') WHERE slug = 'errors';
