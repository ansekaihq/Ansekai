# backend-game-mail, part 1: forms, the guard, the talk with a mail server, letters, templates and pictures

## What this part is

Ansekai is a backend for games. A developer connects own mail accounts to a game, and the game writes to its players through them. This part explains the files that need no database. They answer six questions:

1. **Forms** (`forms.hpp`, `forms.cpp`): is this text allowed in a mail, and in which form?
2. **Guard** (`guard.hpp`, `guard.cpp`): may this server open a connection to that address?
3. **SMTP** (`smtp.hpp`, `smtp.cpp`): how does one mail get to one mail server, and how far did it come?
4. **Letter** (`letter.hpp`, `letter.cpp`): what are the bytes of a whole mail?
5. **Template** (`template.hpp`, `template.cpp`, `page.cpp`, `filling.hpp`, `filling.cpp`): how do rows of parts become HTML and text, in the language of the player?
6. **Pictures** (`picture.cpp`, `pixels.hpp`, `pixels.cpp`, `qr.hpp`, `qr.cpp`, `qr_picture.cpp`, `drawing.cpp`): which pictures does a mail carry, and how is a QR code drawn?

Accounts, stored templates, the queue, the page of the choices and the routes are in [part 2](part-2.md).

Words you need:
- **SMTP**: the protocol of mail servers, commands of one line and answers with a number of three digits. 2xx is yes, 4xx is not now, 5xx is no.
- **TLS**: the encryption around a connection. **STARTTLS** begins it on a connection that is open already.
- **Header**: a line like `Subject: Hello` at the top of a mail. A line break inside of a value would start another header.
- **MIME**: the way a mail holds several versions and pictures.
- **cid**: how the HTML of a mail names a picture that travels in it, like `cid:qr-0`.
- **Loopback**: the addresses 127.x.x.x, they lead to this machine itself.

## How it works from start to finish

```
a template, a language and its values         the words of this server and a design
        |                                              |
        +-- drawn (drawing.cpp): the pictures of both -+
        |                                              |
        v                                              v
 write_template (page.cpp)                     code_letter, test_letter (letter.cpp)
        |  subject, text, html                         |  write_code (page.cpp)
        +------------------> Letter <------------------+
                               |
                               v
                     write_letter (letter.cpp)
                       every address, line and name checked again (forms.cpp)
                               |  the bytes of the mail
                               v
                     Connection::send (smtp.cpp)
                       open_socket asks may_connect (guard.cpp)
                       TLS, login, sender, recipient, text
                               |
                               v
                            Outcome: how far it came and three digits
```

## Files

### `forms.hpp` and `forms.cpp`: one strict form for every text

Everything a customer or a player typed passes here when it is saved and again when a mail is built. So a row that came into the database another way writes no mail.

#### Constants
`kMaxAddress` 254, `kMaxLocal` 64 (the part before the `@`), `kMaxHost` 253, `kMaxLabel` 63 (one part of a host). `kLocalSigns` are the signs an address may have beside letters and digits: `._-+'=&~#$*/^{}`. Signs that old mail servers read as a way to another host (`!`, `%`, `|`) are left out, and so is `?`, because `=?` starts a word that a mail app decodes. `kWordBytes` 42 is how much of a text goes into one word of a header.

#### `letter`, `digit` (private)
Is the sign an ASCII letter or digit.

#### `next_letter(text, at)` (private)
Reads one letter of UTF-8 as a number and moves `at` behind it. The text has to be valid UTF-8.

#### `hidden(value)` (private)
Letters nobody sees but that change what is around them: control characters, marks that turn the direction of a text, spaces of no width, other ends of a line, and the tags of Unicode.

#### `end_of_flag(text, at)` (private)
The flags of England, Scotland and Wales are a black flag with a few hidden letters behind it. This finds the end of such a run, or 0. So the flags stay and any other hidden letter goes.

#### `clean(text, most_letters, lines)` (private)
The work of `clean_line` and `clean_text`. A text longer than four bytes for each allowed letter, or one that isn't UTF-8, gives nothing. A line break becomes a space, or stays when `lines` is true. Hidden letters are left out. The two joiners stay, families of emoji and Persian words need them. Letters are counted and not bytes.

#### `base64(data)` (private)
Base64 with OpenSSL.

#### `valid_host(host)`
A host by its name: small letters, digits and dashes, at least two parts, the last one starts with a letter. `127.1`, `0x7f.1` and `1.2.3.4` are ways to write an address, so they fail. Used for the mail server of an account, the host of an address and the addresses in a template.

#### `strict_address(address)`
One `@`, at most 64 signs before it, no dot at the start, at the end or twice in a row, and a `valid_host` behind it. Nothing in it can end a header or start a second address.

#### `clean_line(text, most_letters)`, `clean_text(text, most_letters)`
The cleaned text, or nothing when it is too long or no UTF-8. The first makes one line of it.

#### `clean_name(text, most_letters)`
The name a mail shows for its sender. One with `<`, `>`, `"`, `@` or a backslash gives nothing, also in the wide and small forms that look the same. So nobody writes an address where the name stands. A name of spaces and joiners alone becomes an empty one. Spaces at both ends go.

#### `header_words(line)`
A line for a header. Plain ASCII stays as it is up to 200 signs. Everything else, also a text with `=?` in it, goes into words of base64 with 42 bytes each, cut between letters. Every word but the first starts on a new line with a space, so it is still one header.

### `guard.hpp` and `guard.cpp`: where a connection may go

A customer names the mail server. The name can lead anywhere, also into the network of the hoster or back to this machine, and somewhere else a second later. So the name says nothing. The address of a socket is looked at when it opens.

#### `kSpecial` (private)
Twenty ranges of IPv4 that aren't the public internet: private networks, loopback, link local with the metadata services of clouds, the ranges for documents and tests, multicast, reserved ones, and 168.63.129.16, which answers every machine inside of Azure.

#### `public_address(address)`
True when the address is in none of them. The number is in the order of the host.

#### `struct TestServer`
The mail server of the end to end tests stands on this machine. `host` is its name, `address` one of loopback, `port` its port and `authority` the file with the certificate that signed its own.

#### `read_test_server(setting)`
Reads `ANSEKAI_MAIL_TEST`, like `mail.test,127.0.0.1:4010,/path/ca.pem`. An empty setting is no test server. The name has to end with `.test`, which nobody can own, and the address has to start with 127. Anything else throws, and the start of the server fails.

#### `may_connect(address, host, test)`
May a socket open to this address? Only IPv4. For the name of the test server only its own address and port are right, and for every other name only a public address.

### `smtp.hpp` and `smtp.cpp`: the talk with one mail server

libcurl speaks SMTP. Whoever runs the other side may answer nothing, answer without an end, or one letter a minute. All one of them can take is the thread of its own mail, for a limited time.

#### Constants
`kTalk` 30 s from the name of the server to the last byte of the text, `kAnswer` 120 s for the answer to the text, `kGoodbye` 3 s, `kConnectSeconds` 20, `kMaxHeard` 64 KiB of answers to one mail.

#### `class Watch`
Holds the sockets of all mails that go out now, at most 256 (`kPlaces`), each with the time it has. curl has places where it waits without a look at its clock, so a thread of the sender looks at this list every second.
- `add(socket, until)`: false when there is no place or the server stops, then the socket isn't opened.
- `until(socket, until)`: gives it another time.
- `close(socket)`: closes it under the lock, because its number may belong to another socket right after.
- `look(now)`: shuts down the sockets whose time is over. Every read and write on them fails from then on.
- `end()`: ends all of them and every one that comes later. `ended()` says whether that happened.

#### `struct MailServer`
`host`, `port`, `username`, `password`, and `hello`, the name of this machine that the server hears first.

#### `enum class Stage`
How far a mail came: `Connect`, `Secure` (TLS), `Login`, `Sender`, `Recipient`, `Data`, `Text`, `Sent`.

#### `struct Outcome`
`stage` and `code` (three digits, 0 when the server said nothing). `unsure`: it has the whole text and never answered. `no_login`: it asks for no login that this server speaks. `wrong_name`: its certificate is of another server. `blocked`: the name leads to an address no mail goes to. `day_is_full`: it said with 5.4.5 that the account sent enough for today. `stopped`: this server ended the talk because it stops. `took`: how long it was.

#### `class Connection`
One connection for a few mails, one after the other. It belongs to one thread. `Talk` is what the callbacks of curl know: plain numbers only, because nothing in them may throw through curl.

#### `Connection::Connection(server, watch, test)`
Sets up curl. On port 465 TLS starts with the connection, on the others the server has to offer it (`CURLUSESSL_ALL`). TLS 1.2 or newer, the certificate and its name are checked, no proxy, IPv4 only, only `AUTH=PLAIN` and `AUTH=LOGIN`. An option curl doesn't take throws. For the test server the connection goes to its address and its authority is trusted.

#### `Connection::open_socket` (private)
curl asks here for every socket. It looks at the address with `may_connect`, lets one mail open one socket only, and gives it to the `Watch`. What a connection before it heard is forgotten.

#### `Connection::close_socket` (private)
Closes a socket through the `Watch`. When it ended before the server said a word about this mail, it was the connection of the mails before.

#### `Connection::start_tls` (private)
TLS begins. Whatever was said before it counts for nothing any more, somebody in the middle could have said it.

#### `Connection::hear` (private)
One line of the server. It counts the bytes and looks at the time, then reads the number of the last line of an answer. The state goes on step by step: `334` after TLS means it asked for the login, `235` after that means the login worked, and each yes after it is the next stage. The first number of 400 or more is kept as the refusal.

#### `Connection::give` (private)
Gives curl the next piece of the mail. Without a login it stops: a server that takes mail from anybody is no mail account of a customer. After the last byte the time for the answer begins, and from here on the mail may have arrived whatever happens.

#### `Connection::~Connection`
curl says goodbye. It has 3 seconds for it.

#### `Connection::send(from, to, message)`
Hands one mail over. Many servers close after a mail or two. When a connection that was used before ended and no byte of the text was given away, it is tried once more on a new one. When the text was given but no answer came, the connection is ended, or the next mail would take the late answer for its own.

#### `Connection::send_once(from, to, message)` (private)
One try. It sets the addresses and the size, runs curl, and turns the result into an `Outcome`. What curl says about TLS comes first. After a login the stage of the talk counts.

### `letter.hpp` and `letter.cpp`: the bytes of a mail

#### `struct Letter`
`from`, `sender_name`, `to`, `subject`, `text`, `html` (only `page.cpp` writes it), `pictures` (the name after `cid:` and the PNG), `token` (letters and digits, the same in every try) and `headers` (`List-Unsubscribe`, `List-Unsubscribe-Post` and `Reply-To`, no other one).

#### Constants
`kLine` 76 signs of base64 in a line, `kMaxSubject` 200, `kMaxText` 300000, `kMaxName` 60.

#### `body_of(text)`, `date_of(now)` (private)
Base64 in lines, so nothing in a text can end the mail. And the date like mails write it.

#### `write_letter(letter)`
The whole mail. It checks both addresses, the subject, the text, the name and the token once more and throws when one isn't in its form. The Message-ID is the token with the domain of the sender: a mail app shows two tries as one mail. Headers are `Date`, `From`, `To`, `Subject`, `Message-ID`, `Auto-Submitted: auto-generated` and those of `headers`. One with another name, or with a line break or a letter outside of ASCII in it, throws too: a mail from an address of ours comes to the main from another server, in its parts. A mail with HTML has both versions (`multipart/alternative`), one with pictures holds them beside the HTML (`multipart/related`).

#### `struct CodeWords`, `code_words(type, game, code, tr)`
The subject and the words of a mail with a code. The types are `reset`, `verify`, `change` for the new address and `move` for the one the account leaves. The words are of this server, in English or Turkish, whoever has the game: players learn to trust them. They have five roles:

| Role | What it says |
|---|---|
| `what` | What the code is for |
| `code` | The code, in two groups of four letters |
| `life` | The code works for 30 minutes |
| `not_you` | What to do when the player never asked for it. A `move` mail says that somebody may be in the account |
| `game` | The name of the game |

The name of the game is in the subject and the code isn't: a locked phone shows the subject. A code that isn't eight letters throws. The panel shows the same words while somebody designs the mail.

#### `code_letter(type, from, sender_name, to, game, code, tr, design, names, to_stranger)`
The mail with a code. It puts the words of `code_words` into the design of the game with `write_code`. `names` says how the HTML calls the pictures, like `cid:qr-0`. Their bytes come into the letter later. With `to_stranger` the name of the game isn't in the subject: a code from an address of ours to a mailbox nobody proved may reach somebody who never heard of the game, and that name is a text of its developer.

#### `test_letter(from, sender_name, to, game, tr)`
A mail of text alone that shows an owner that an account works.

### `template.hpp` and `template.cpp`: parts become a mail

A developer puts known parts with plain texts together. The parts stand in rows, up to three beside each other, and each has its looks. There is one design, and each text has a version for each language. `template.cpp` reads a template and checks all of it. The HTML is written in `page.cpp` and nowhere else. No text anybody typed is ever HTML or a style, and an address has to pass its own check.

#### Types
- `ParameterKind`: `Text` (the code of the game wrote it), `Player` (a player did, like a name), `Link` (the last part of an address, like the id of an invite), `Picture` (the whole address of a picture, only from the host of its sample).
- `Parameter`: `name`, `kind`, `sample` for the preview and `most` letters.
- `Texts`: one text in each language that has it, by the name of the language like `tr` or `pt-BR`.
- `Part`: a `type` of `Heading`, `Text`, `Button`, `Code`, `Image`, `Qr`, `Line` and `Space`, with `text`, `url` and `image`. `url` is where a button leads, where a picture lies that isn't in the mail, or what a QR code holds. `image` is the id of a picture, of a QR code the logo in its middle. `role` is only there in a mail with a code: which of the words of this server stands here. The other fields are its looks, see below.
- `Template`: `subject`, `languages`, `language` (one of them, a mail has it when nobody asks for another; these pages call it the first language), `stops` and `warns` (what happens with a language that isn't there), `background`, `card` (the color behind the parts), `font` (empty is the one of the phone or the computer), `parameters` and `rows`.
- `Written`: `subject`, `text`, `html`. `Footer`: `game`, `address`, `link`. `FootText`: the three lines below a mail in one language. `Picture`: `data`, `width`, `height`.
- `TooLarge`: thrown for a mail that grows without an end.

#### What a part has
A field that is left out has the value of this table. The panel starts a part with the same values.

| Type | Words | Looks |
|---|---|---|
| `heading` | 150 letters | `ink` `#17151f`, `size` 26, `above` 0, `below` 12 |
| `text` | 5000 letters, also with line breaks | `ink` `#3d3a46`, `size` 16, `above` 0, `below` 16 |
| `button` | 60 letters, and a `url` | `ink` `#ffffff`, `fill` `#5b4bff`, `size` 16, `corners` 24, `above` 8, `below` 20, `wide` false |
| `code` | 100 letters | `ink` `#17151f`, `fill` `#f6f3ee`, `size` 24, `corners` 14, `above` 8, `below` 16, `wide` false |
| `image` | What it shows, 150 letters or nothing, and the `image` or a `url` | `corners` 14, `width` 100, `height` 0, `above` 0, `below` 18 |
| `qr` | None, but a `url`: what it holds. An `image` when it has a logo | `dots` `soft`, `eyes` `soft`, `ink` `#17151f`, `accent` `#17151f`, `fill` `#ffffff`, `corners` 14, `width` 40, `above` 4, `below` 18, `align` `center` |
| `line` | None | `fill` `#e4dfd6`, `height` 1, `above` 8, `below` 22 |
| `space` | None | `height` 24 |

`ink` is the color of the letters, `fill` the one of the box or the line. Of a QR code `ink` is the color of its squares, `accent` the one of its three corners and `fill` the one behind them. Numbers are points: `size` 11 to 44, `corners` 0 to 40, `above` and `below` 0 to 80, `height` 1 to 12 of a line, 4 to 120 of a space and 0 to 600 of a picture. A picture with the height 0 has the one it brings, any other height cuts it to that shape. `width` is 10 to 100 percent of the place of a picture and 20 to 100 of a QR code. `wide` gives a button or a code box its whole place. All but a line and a space have `align` too: `left`, `center` or `right`, and `left` when nothing else stands in the table.

A heading, a text, a button and a code box have a `font`, one of the names of `fonts()`. Without it they have the font of the mail, only a code box has `mono`. The shapes of a QR code are words: `dots` is `square`, `soft`, `round` or `smooth`, `eyes` (its three corners) is `square`, `soft`, `round` or `drop`.

#### Constants
| Name | Value | Meaning |
|---|---|---|
| `kMaxSubject`, `kMaxHeading`, `kMaxAlt` | 150 | Letters of a subject, a heading, the words of a picture |
| `kMaxText` | 5000 | Letters of one text part |
| `kMaxLabel`, `kMaxCode`, `kMaxUrl` | 60, 100, 500 | A button, a code part, an address |
| `kMaxParts`, `kMaxBeside` | 30, 3 | Parts of one template, parts of one row |
| `kMaxLanguages`, `kMaxParameters` | 20, 20 | Of one template |
| `kMaxImages`, `kMaxPictures` | 3, 10 | Pictures of one template with the logos of its QR codes, and the places pictures stand in |
| `kMaxQrs` | 3 | QR codes of one template, each may be another one for each player |
| `kMaxShapes` | 3 | Pictures of one template that are cut, every size of one is another file in the mail |
| `kMaxValue`, `kMaxValues` | 2000 letters, 16000 bytes | One value, all of a mail |
| `kMaxTexts`, `kMaxAllTexts` | 64000, 160000 bytes | All texts of a template in one language, and in all of them |
| `kCardRows` | 6 | Rows of the small picture in the list of the panel |
| `kReadable` | 2.5 | The least contrast a word has in a mail with a code |
| `kScannable` | 3 | The least contrast the squares and the corners of a QR code have to what is behind them |

#### `struct Number`, `struct Kind`, `kinds()`, `kind_of(type)` (private)
The table above as code: for each type how many letters it may have, whether it needs a text, which looks it has, their limits and the values of a fresh part.

#### `valid_name` (private)
A parameter is called with small letters, digits and `_`, 40 at most, and starts with a letter.

#### `only_texts(object, names)`, `has_only(object, names)`, `text_of(object, name)` (private)
An object with these fields only, the first one takes only texts in them. A field that isn't known is refused and not left out: whoever sent it thinks that it does something.

#### `valid_url(url, parameters)` (private)
Where a button may lead: `https://`, a host by its name without a port or a user, then only signs an address has. A parameter may only stand behind the host, and only one of the kind `Link`. The address of a picture and the link in a QR code pass the same check.

#### `host_in(url)`, `picture_from(url, sample)`, `valid_picture_url(url, parameters)` (private)
The host of an address in small letters. Then the address of a picture that came as a value: like the one of a button, with no step out of its folder and with the host of the sample. So the developer says with the sample where the pictures lie, and nobody brings one from elsewhere. The last one is for the design: an address like the one of a button, or one parameter of the kind `Picture` with nothing around it.

#### `valid_qr(holds, parameters)` (private)
What a QR code may hold: a link like the one of a button, or a code of letters, digits, spaces, `-` and `_`. Into a link go parameters of the kind `Link`, into a code those of the kinds `Text` and `Link`. What a player typed never gets in. With the samples in it, it has to be one `filled_qr` takes.

#### `struct Refused`, `blank`, `color_of`, `font_of`, `texts_of` (private)
`Refused` holds the word for what is wrong, it is thrown out of the depths of a template and caught in `read_template`. `font_of` takes the names of `fonts()` and nothing else. `texts_of` cleans a text in each language and takes only languages the template has. An empty text isn't kept: the mail has the text of its first language there.

#### `read_qr(one, part, content)` (private)
What only a QR code has: its shapes, what it holds and its colors. `ink` and `accent` are darker than `fill` and have a contrast of at least 3 to it, because many cameras find nothing in a code that is light on dark (`hard_to_scan`).

#### `part_of`, `read_rows`, `read_parameters`, `read_content` (private)
One part, all rows, the parameters, and the whole. A subject and the text of a part have to be there in the first language, any other language may miss some. A picture has an `image` or a `url` and never both. The sample of a parameter of the kind `Picture` has to be an address of a picture itself (`invalid_sample`).

#### `from_first(old)` (private)
A template that 1.21.0 saved: one language, one color for its buttons and a list of parts. It becomes a template with one language and one part in each row. Such versions stay in the database as they are, a mail may wait with one.

#### `read_template(content, wrong)`
Reads the JSON of a template in either form and checks all of it. `wrong` gets the word for the first thing that is wrong: `invalid_template`, `invalid_subject`, `invalid_color`, `invalid_font`, `invalid_language`, `too_many_languages`, `too_many_parameters`, `invalid_parameter`, `invalid_sample`, `no_parts`, `too_many_parts`, `invalid_part`, `invalid_text`, `invalid_url`, `invalid_image`, `invalid_picture_url`, `invalid_qr`, `hard_to_scan`, `mail_too_large`, `too_many_images`, `too_many_qrs`, `too_many_shapes`.

#### `read_code_design(content, wrong)`
Reads the design of a mail with a code. It has only `background`, `card`, `font` and `rows`: no subject, no languages, no parameters. Each word of this server stands there exactly once (`words_missing`), named by its `role`: the code in a code box, the others in a text or a heading. A part can't bring words of the developer, also not a picture. A word whose contrast to the color behind it is below 2.5 is refused (`hard_to_read`). Pictures, lines and spaces may stand between the words. A QR code and a picture from an address may not: nobody sees what the one says and where the other comes from.

#### `code_design(accent, logo, width)`
How a mail with a code looks before anybody changed it: the logo when there is one, then `what`, the code in the color, `life`, `not_you` and `game`. `#5b4bff` without another color.

#### `template_json(content)`, `template_card(content)`, `images_of(content)`, `samples(content)`
The template as it is saved, only with known fields, a design of a mail with a code without everything about words. A font and a height of a picture are only written when there is one, so a template without them reads on a server of 1.22.0 too. The first six rows in the first language alone, for the small pictures of the panel. The ids of its pictures and of the logos in its QR codes, each once. The samples in place of values.

#### `pick_language(content, asked)`
The language a mail goes out in. Large and small letters are the same, and so are `_` and `-`.
1. Nothing asked: the first language of the template.
2. The language itself.
3. The one it belongs to: `tr` for `tr-TR`.
4. Another one that belongs to the same: `pt-BR` for `pt` or `pt-PT`.
5. The first language, or nothing when the template `stops`.

#### `read_values(content, given, wrong, name)`
The values of a mail, cleaned. Every parameter has to be there (`missing_param`), in its length, and all together within `kMaxValues` (`bad_param`). Only a `Text` may have line breaks. A value that isn't known is left out. A value of the kind `Picture` is an address on the host of its sample. Then every address and every QR code is looked at with the values in it: an address that would step out of its folder or gets too long, and a QR code `filled_qr` doesn't take, are `bad_param` with the name of the first parameter that stands there.

### `page.cpp`: the HTML and the text of a mail

The functions of `template.hpp` that write. The page is made of tables that mail apps understand, 560 points wide at most. Everything in it travels in the mail, only a picture with a `url` is loaded by the mail app.

#### Constants
| Name | Value | Meaning |
|---|---|---|
| `kMaxMail`, `kMaxLines` | 95000 bytes, 400 | The HTML of a mail. Gmail hides what comes after a little more, and the choices of the player stand at the end |
| `kMaxSubjectLetters` | 200 | A longer subject is cut |
| `kInside`, `kBetween` | 496, 14 points | Between the two sides of a mail, between two parts beside each other (`template.hpp`) |

#### `place_of(beside)`
How many points a part has: 496 alone, 241 of two, 156 of three beside each other. The panel draws with the same numbers.

#### `struct FootWords`, `kFoot`, `base_of`, `foot_words`, `why_of` (private)
The three lines below a mail in fifteen languages: English, Turkish, German, Spanish, French, Italian, Portuguese, Dutch, Polish, Russian, Ukrainian, Japanese, Korean, Chinese and Arabic. `pt-BR` has the words of `pt`. A language without words here gets the English ones.

#### `right_to_left(language)` (private)
Arabic, Hebrew, Persian and Urdu begin on the right. `left` is where a line begins, so in these languages it is the right side.

#### `without_gaps(text)`, `first_letters(text, most)` (private)
At most one empty line in a row. The first letters of a text, cut between letters.

#### `fonts()`, `font_style(name, mail)`
Twelve fonts by their names: `system`, `arial`, `verdana`, `trebuchet`, `rounded`, `georgia`, `times`, `palatino`, `impact`, `comic`, `courier` and `mono`. Behind each name stands what a mail app looks for: the font itself, then the nearest ones of the systems that don't have it. A template has only the name. `font_style` is private and gives the style of a part: its own font, else the one of the mail, else `system`.

#### `frame(content, language, rows, below)`, `words_of(texts, language, first)` (private)
The page around the rows, with its colors and its language. And the text in a language, or the one in the first language when it has none.

#### `struct Writer` (private)
Puts the rows together, once as HTML and once as a text. `cell` is one part: a `case` for each type gives what stands in its cell, the look of the cell and the lines of the text. `picture` writes the `<img>` of a picture and of a QR code. One that travels in the mail has its shape already, one from an address gets its height for the mail app to cut it, and not every app can. What a QR code holds stands in its alt and in the text version, for whoever can't scan it. `cell_html` puts the space and the side around it, a long word breaks inside of it. `write` goes through the rows, parts beside each other get a table of their own. It stops with `TooLarge` while the mail grows and not at the end.

#### `html_text(text)`
`&`, `<`, `>`, `"` and `'` as entities, a line break as `<br>`. Every text of anybody comes through here, also on the page of the choices.

#### `foot_texts(game)`
The lines below a mail in every language that has its own, with the name of the game. The panel shows them below the mail in the editor.

#### `write_template(content, language, values, pictures, footer)`
Writes the mail in one of its languages. A text without words in it stands there in the first language, so a mail never has a hole. The addresses of the pictures come from the caller by the names of `picture_name`, inside of a mail `cid:` and that name. Below the parts, outside of what a developer can change, stands why the mail came, the address of the sender and two links: no more of this kind, no more from this address. They have the font of the mail and a color that fits the background, so they can always be read. Too large or too many lines throws `TooLarge`.

#### `write_code(design, words, subject, language, pictures)`
Puts the words of `code_words` into a design and writes it. A picture says the name of the game to whoever can't see it. Nothing stands below such a mail, nobody turns it off: a player asked for each of them.

### `filling.hpp` and `filling.cpp`: values in a text, and colors

What reading a template, drawing its QR codes and writing a mail all need.

#### Constants
`kMaxFilled` 60000 bytes for one part with its values, `kMaxFilledUrl` 4000 for an address. `kPhoneDigits` 6: from here on digits of a player get marks too.

#### `each_piece(text, parameters, plain, named)`
Walks through a text with names in braces, like `Hi {player}`. A name that is no parameter is a text like any other. A value is never read for names again.

#### `percent(text)` (private)
Writes a value for an address, everything but letters, digits and `-._~` as `%XX`.

#### `without_links(text)` (private)
Puts a sign nobody sees behind `.`, `:`, `/` and `@`, and behind digits when there are six or more. So a name like an address or a phone number is nothing to click in a mail app.

#### `filled(text, parameters, values)`, `filled_url(url, parameters, values)`
A text or an address with the values in it. In an address a value of the kind `Picture` is the whole of it and stays as it is, `read_values` looked at it. Every other one goes through `percent`. Both throw `TooLarge` while they grow and not at the end.

#### `filled_qr(holds, parameters, values)`, `is_code(text)`
What a QR code holds with the values in it: a link that begins with `https://` and has no step out of its folder, or a code. The camera of a phone opens whatever looks like an address, so anything else gives nothing. An empty one and one over 200 bytes (`kMaxQrText`) give nothing too. `is_code` takes ASCII letters, digits, spaces, `-` and `_` only.

#### `steps_out(url)`
Does the address have a step `.` or `..`. A browser would follow it to another page.

#### `is_color(color)`
`#` and six small hex digits, and nothing else that a style could take.

#### `light_of(color)` (private), `contrast(one, other)`, `letters_on(color)`
How much light a color gives. How well one color can be read on another, 1 is not at all and 21 is black on white. Dark or white letters, whichever has more contrast on the color.

### `picture.cpp`: a clean PNG

#### `sum_of`, `number_at` (private)
The CRC-32 behind every chunk of a PNG, and a number of four bytes.

#### `clean_png(data)`
Takes a PNG apart and keeps `IHDR`, `PLTE`, `tRNS`, `IDAT` and `IEND`. Texts, profiles and everything behind the end fall away. Every sum is checked. A picture that isn't whole or larger than 1200 points on a side (`kMaxPictureSide`) gives nothing.

### `pixels.hpp` and `pixels.cpp`: the points of a picture

`clean_png` keeps the bytes of a picture packed. To cut one or to draw a logo the server needs its points. zlib packs and unpacks, the rest of the format is written here.

#### `struct Pixels`
`width`, `height` and `data`, four bytes for each point: red, green, blue and how much the point covers what is below it.

#### Constants
`kMaxSide` 1200 points, the same `clean_png` takes. `kPalette` 256 colors.

#### `number_at`, `number`, `nearest`, `foreseen`, `chunk`, `packed`, `png_of` (private)
Numbers of four bytes, the five filters of PNG that tell a byte by its neighbours, and the pieces of a file with their sums.

#### `read_png(png)`
Unpacks a PNG with eight bits for a color and without steps, which is what the panel makes of any picture. Gray, colors and a palette all work, also with clear points. The sides are looked at first. The data has to unpack to exactly the bytes these sides ask for, so a small file can't take more memory than that. Every other picture gives nothing, also one with sixteen bits, with two heads or with a color its palette doesn't have.

#### `with_palette`, `with_colors` (private), `write_png(pixels)`
Packs a PNG. A picture of at most 256 colors, like a QR code, has a palette and one byte for a point. Any other one has three bytes, or four when it has clear points, and each line gets one of two filters, whichever leaves the smaller numbers. zlib packs at level 4, which takes a third of the time of its best one.

#### `cut_to(pixels, ratio)`, `fit_into(pixels, width, height)`
The middle of a picture, as wide for its height as the ratio says. And a picture in a box: as large as it fits, with clear points around it, each new point mixed from the ones it covers.

### `qr.hpp` and `qr.cpp`: a text becomes a QR code

A mail runs nothing, and most mail apps draw no SVG. So the server makes the code and draws it as a PNG.

#### Types and constants
`Modules` says which squares are dark: `side`, `dark` and `at(x, y)`, which is false outside of the code. `QrLook` has the shapes and the colors for the drawing, `kQrDots` and `kQrEyes` are the names of the shapes. `kMaxQrText` 200 bytes, more would make squares too small for a camera in front of a screen. `kVersions` 20, the largest code has 97 squares on a side. `kRepair` and `kBlocks` are the tables of the standard.

#### `bytes_in`, `room_in`, `times`, `repair_of` (private)
How many bytes a code of a size holds, and how many of them are for the text. The others repair the code when a part of it can't be read, by the way of Reed and Solomon.

#### `held`, `dealt` (private)
The text with its length and a filling up to the end. Then the same in blocks that are dealt out like cards, so a stain takes a little of each block and not all of one.

#### `struct Sheet`, `draw_marks`, `draw_format`, `draw_text` (private)
The code while it is made. The marks a camera looks for stand fast: the three corners, the small squares and the lines between them. The format says how strong the code is and which mask lies on it. The text runs around them in pairs of columns.

#### `turned`, `trouble` (private)
The eight masks turn some squares around. `trouble` counts what makes a code hard to read: long runs, blocks of one color, and what looks like a corner.

#### `qr_modules(text, strong)`
Takes the smallest size the text fits into, tries all masks and keeps the one with the least trouble. A strong code is read with 30 percent of it covered, by a logo for example, any other one with 15. An empty text and one that is too long give nothing.

### `qr_picture.cpp`: a QR code is drawn

#### Constants
`kQuiet` 4 empty squares around a code, a camera finds its edge by them. `kSamples` 4 looks into a point on each side, for smooth edges. `kLeastScale` 4 and `kMostScale` 20 points for a square. `kHole` 0.22 of a side for the logo.

#### `struct Box`, `color_of`, `struct Canvas` (private)
A box with a radius for each corner, a color as numbers, and a sheet where a shape covers a part of a point.

#### `class Dots`, `draw_eye`, `hole_of` (private)
`Dots` draws one square. `soft` and `round` ones have a thin gap between them, with a wider one a code is hard to read from the side. `smooth` ones flow into each other and are round only where nothing stands beside them. Each shape is worked out once for a code. `draw_eye` draws one of the three corners, a `drop` points to the middle of the code. `hole_of` is the place of the logo, 5 squares at least.

#### `qr_scale(modules, points)`, `qr_logo_side(modules, scale)`
How many points a square gets: a code has twice as many as the mail shows, for the screens of phones, but a square never less than 4 or more than 20. And how large the logo is, half a square stays free around it.

#### `draw_qr(modules, look, logo, scale)`
Draws the squares, the three corners and the logo on `fill`. No square stands below the logo. The logo has round corners, but not when `dots` is `square`.

### `drawing.cpp`: the pictures of one mail

#### `class Kept`, `kept()` (private)
The same template goes to thousands of players. What is the same in all of their mails is made once and kept in memory, 16 MB at most (`kMaxKept`), and what was used longest ago goes first. A picture never changes behind its id, so nothing in here gets old. A mutex guards the map and is free while a picture is made.

#### `width_of`, `cut`, `logo_of`, `qr` (private)
How many points a part is wide. `cut` takes the middle of a picture and leaves its points as they are: a smaller one of a drawing with few colors gets thousands of them and is the larger file. `logo_of` brings a logo to the size of its place and keeps it. `qr` makes and draws one code, strong when it has a logo.

#### `picture_name(part, place, number)`
The name of a picture inside of a mail: `qr-0`, `qr-1` and so on for QR codes from the top, the id for a picture, and the id with its size like `<id>-248x62` for one with a height.

#### `needs_drawing(content)`, `names_of_pictures(content, values, images)`
Whether a mail has a QR code or a picture with a height, which take time to make. And the names of all its pictures without making them, so the HTML is written first.

#### `drawn(content, values, images, whole)`
All pictures a mail carries, by these names. A QR code with a parameter in it is drawn for each mail, one without is kept. A logo that isn't there is left out, the code can be read without it. A picture that stands at two places in one size is in the mail once. `whole` is for the preview: a browser cuts the pictures by itself.

## Things that bite

- **Clean twice.** A text is cleaned when it is saved and again when it is sent. Don't take the second one out because the first one is there.
- **A text beside HTML isn't cleaned in `write_letter`.** Cleaning would take out the marks of `without_links`. `write_template` made it from clean parts.
- **Nothing in the callbacks of `Connection` may throw.** They run inside of curl.
- **`unsure` isn't `failed`.** The mail may have arrived. Only the sender decides whether it goes again.
- **`ANSEKAI_MAIL_TEST` is for tests.** It opens exactly one address of this machine for one name below `.test`.
- **The choices stay the last thing of a mail.** The limits of size and lines are there so that a mail app doesn't hide them.
- **Templates lie in the database in two forms.** `read_template` takes both, `template_json` writes only the one with rows and languages. Don't take `from_first` out while such versions are there.
- **The words of a mail with a code are in no design.** A design names them by their role, and `code_letter` puts them in when the mail goes out.
- **The panel draws a mail too.** `mail-view.tsx` has the same numbers as `page.cpp`, `qr-picture.tsx` the same as `qr_picture.cpp`, and `fonts.ts` the same list as `fonts()`. A change here is a change there.
- **A height is made at two places.** The server cuts a picture that travels in the mail. One from an address is cut by the mail app, and some press it together instead.
- **The QR codes of a mail are counted at two places.** `drawn` and `Writer` both number them from the top. When only one of the two changes, a code stands at the wrong place.
- **A value is checked where it ends up.** `read_values` looks at an address and at a QR code with all values in them. A single value says too little.

## How to change it

**A new part of a template.** Add it to `Part::Type`, a line to `kinds()` with its letters, its looks and its first values, and a case to `Writer::cell` in `page.cpp` for the HTML and the text. Every text goes through `html_text`. Add it to `game_mail_test.cpp` and to the editor of the panel (`mail/templates.ts`, `mail/mail-view.tsx`).

**A new look of a part.** Add the field to `Part`, its limits to `kinds()`, write it in `template_json` and use it in `Writer::cell`. A color goes through `color_of`, a number is a `Number` with its limits.

**A new font.** Add a line to `fonts()` in `page.cpp` and the same one to `mail/fonts.ts` of the panel. Take one that phones or computers come with, and name the nearest ones for the others behind it.

**A new shape of a QR code.** Add its name to `kQrDots` or `kQrEyes` in `qr.hpp`, draw it in `Dots` or `draw_eye`, and the same in `mail/qr-picture.tsx`. `codes_can_be_seen` in `mail_pictures_test.cpp` goes through all names and looks into the middle of each square. Try it with the camera of a phone too.

**A new language for the lines below a mail.** Add a line to `kFoot`, and its name to `right_to_left` when it begins on the right.

**A new mail with a code.** Add its words in both languages to `code_words`, then follow [part 2](part-2.md#how-to-change-it).

**A new sign in an address.** Change `kLocalSigns` and the two lists of the unit test. Think about headers, SMTP commands and old mail servers first.

**Another limit.** The constants are at the top of each file. Raise `kMaxMail` only when mail apps show more than they do today.
