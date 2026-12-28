-- Mail: QR codes, fonts, pictures from a URL and pictures with a height
UPDATE docs SET body = replace(body, $old$| Picture | Any picture your browser can read, the panel makes it small. It travels inside the mail, a mail app loads nothing from anywhere |
| Line, Space | Something between the others |
$old$,
$new$| Picture | Any picture your browser can read, the panel makes it small and it travels inside the mail. Or one from a URL |
| QR code | An `https` link or a code to scan, with your logo in its middle |
| Line, Space | Something between the others |
$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$Mail apps know no free places on a page, so a part stands in a row, at the left, the middle or the right of it.

$old$,
$new$Mail apps know no free places on a page, so a part stands in a row, at the left, the middle or the right of it.

**Fonts** are picked for the whole mail in its settings, and for a part in its components. Mail apps load no fonts, so the list has the ones phones and computers come with. A device without the picked one shows the nearest it has.

### QR codes

A QR code holds an `https` link like `https://yourgame.com/join/{id}`, or a code of letters, digits and dashes like `{code}`. With a parameter in it each player gets one of their own. It can hold 200 letters, and a short one is easier to scan. Pick the shapes of its squares and corners, its colors and a logo for its middle. The squares have to be clearly darker than what is behind them, or no camera finds them.

The link or the code also stands in the mail for whoever sees no pictures. A mail has at most 3 QR codes.

### Pictures

**In the mail** is the safe choice: the picture is there at once, in every mail app. **From a URL** loads it from your server when the player opens the mail, some mail apps ask the player first. The address needs `https`, and a parameter can be the last part of it, like `https://cdn.yourgame.com/items/{id}.png`. Or the whole address comes from your code, with a parameter of the kind **Address of a picture**. Its sample says from which domain your pictures come, an address from another one ends the call with `bad_param`.

**Own height** gives a picture a shape: its middle fills the box. A picture in the mail is cut by the server and looks the same everywhere. One from a URL is cut by the mail app, and some press it together instead.

$new$) WHERE slug = 'mail';
UPDATE docs SET body = replace(body, $old$| End of a link | The only kind that goes into the address of a button, behind the domain, like `https://yourgame.com/gifts/{id}` |
$old$,
$new$| End of a link | The only kind that goes into the address of a button, a picture or a QR code, behind the domain, like `https://yourgame.com/gifts/{id}` |
| Address of a picture | The whole address of a picture from a URL, from the domain of its sample |
$new$) WHERE slug = 'mail';
