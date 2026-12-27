-- The page of Mail: addresses of your own, templates, mails from server code and codes for a forgotten password, a proven email and another one
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('mail', 'Mail', 'Modules', 170, $doc$# Mail

A game writes to its players from an address of its own. You connect a mail account you already have, design the mails on the **Mail** page of the game, and your code or [Kumi](kumi) sends them by their name. The codes for a forgotten password, a proven email and a changed one go out through the same account.

## Connect an address

**Connect an address** on the Mail page takes what your provider calls SMTP:

| Field | What it is |
| --- | --- |
| Address players see | The sender, like `no-reply@yourgame.com`. Your provider has to let the account send from it |
| Sender name | What stands beside the address, up to 60 letters |
| Server and port | The name of the mail server, like `smtp.example.com`, and 465, 587 or 2525. The connection is always encrypted |
| User name and password | The login of the mail account. Gmail and some others want an app password |
| Mails a day your provider takes | The most the game sends from this address in 24 hours |

| | Solo | Studio | Live |
| --- | --- | --- | --- |
| Addresses in a game | 1 | 5 | No limit of the plan, 100 at most |

With a smaller plan the main address goes on, then the oldest ones. The others stay connected and send nothing until the plan has room for them.

The password is locked with a key of the server and never shown again. It only goes to the mail server it was saved for: another server, port or user name asks for it again. Only the owner of the game reaches this page, no deploy key and no connected app does. You get a mail when an address was saved, removed or made the main one.

### The test

**Send a test** sends a mail to the email of your Ansekai account. Players get nothing from an address before a test of it came through, and an address, a login or a server you change needs a new one. When a test fails the page says where it stopped, like a password the server refused or a sender your provider doesn't know yet. You have ten tests an hour.

### The main address

The first address is the main one, it has the mark **Sends the codes**. The codes of players go out there, and every mail of your code that names no address. **Send the codes from here** makes another one the main address.

## Templates

**New template** opens the designer. A mail is made of parts, you put them in order and never write HTML:

| Part | What it is |
| --- | --- |
| Heading, Text | Words, 150 letters for a heading and 5000 for a text |
| Button | Up to 60 letters and an `https` address |
| Code box | Something to copy, like a gift code, up to 100 letters |
| Picture | Any picture your browser can read, the panel makes it small. It travels inside the mail, a mail app loads nothing from anywhere |
| Line, Space | Something between the others |

Your code calls a template by its name, small letters, digits and dashes like `gift-code`.

### Parameters

`{code}` in the subject or in any text of the mail is filled in when your code sends it. Each parameter has a kind that says where its value comes from:

| Kind | For |
| --- | --- |
| Text from your code | Anything your code writes, with line breaks |
| Typed by a player | A name or a message of a player. It stays one line, and an address in it doesn't turn into a link |
| End of a link | The only kind that goes into the address of a button, behind the domain, like `https://yourgame.com/gifts/{id}` |

A value is always a text, tags in it show as they are. One you add takes up to 2000 letters, those of the starters take fewer. The sample beside it is only for the preview and the test.

### Look and preview

**Look** has the color of the buttons, the background and the language of the last lines, English or Turkish. The preview is written by the server with the code that writes the mail, so it is the mail as a player gets it, on a computer or a phone. **Send it to me** saves the template and sends it to you from the main address, with the samples.

Every save counts at once for the next mail. Mails that wait keep the version they were written with, and mails that wait for a template you delete don't go out.

**Mails with codes** gives the mails with codes your color and your logo. Their words are the same in every game, in English or Turkish.

## From Luau

```luau
ansekai.on("player.verified", function(ctx, event)
  local sent, why = ansekai.mail.send(event.player, {
    template = "gift-code",
    params = { player = ansekai.data.get(event.player, "name") or "you", code = "WELCOME" },
    key = "welcome",
  })

  if why == "opted_out" then
    ansekai.data.set(event.player, "gift", "WELCOME") -- The game shows it instead
  end
end)
```

`ansekai.mail.send(player, options)` works in plugins, loops and rooms:

| Option | What it is |
| --- | --- |
| `template` | The name of a template |
| `params` | A value for every parameter of the template: a text, a number or true and false. One the template doesn't have is left out |
| `from` | One of the connected addresses, the main one without it |
| `key` | Up to 100 letters. The same key sends a player nothing twice |

A run only puts the mail in line, it goes out once the run is saved. A run that fails sends nothing, and neither does **Try it** in the panel. In a room on another server than its game the call counts by itself, like a write of data there, see [Rooms](rooms).

You name a player and never an email: your code doesn't learn the address, and the mail goes to the one the player has when it leaves.

A mail that can't go out breaks nothing, the call gives `false` and a word:

| Answer | Means |
| --- | --- |
| `true` | It is in line |
| `true`, `already_sent` | A mail with this key is in line or went out before, nothing new was made |
| `false`, `mail_off` | No address is connected, this one has no test that came through, or the plan has no room for it |
| `false`, `unknown_sender` | The address in `from` isn't connected to this game |
| `false`, `unknown_template` | No template has this name |
| `false`, `missing_param` | A parameter of the template got no value |
| `false`, `bad_param` | A value is longer than its parameter takes, all of them together are over 16 KB, or the end of a link leads out of its place |
| `false`, `mail_too_large` | The mail is too long with these values in it |
| `false`, `player_not_found` | The game has no such player |
| `false`, `no_email` | A guest, or an email no mail can go to |
| `false`, `not_verified` | The player never proved the email |
| `false`, `opted_out` | The player turned off mails of this kind or from this address |
| `false`, `invalid_key` | The key is over 100 letters or isn't one line |
| `false`, `too_many` | The player got ten mails of your code in the last 24 hours |
| `false`, `queue_full` | Too many mails of your games wait already |

The logs of the code say it too, without the email of the player. `opted_out` isn't in the logs, it is no mistake of the code. An option with another name, or a table as a value, is an error of the code like any other. Every send counts as one of the data calls a run has, see [Luau](luau#limits).

### Sent once

A key belongs to a player: `welcome` goes out once to each of them, however often the hook or the timer runs. It is remembered for 30 days. When a mail ends without going out its key is free again. A mail the server took without an answer isn't sent again, so nobody gets it twice.

## From Kumi

**Send mail** is a node of plugins, loops and rooms. Pick the **Template** and it gets an input for each of its parameters, pick **From** or leave it on **The one for codes**, and wire the player. A text in **Only once** is the key. **Sent** is true when the mail is in line, the logs say why it isn't. When the template got other parameters since, a button on the node takes them.

## Who gets mails

Only a player with a proven email gets mails of your code. Anybody can register with the email of somebody else, so nothing but a code goes to an email nobody proved. A player proves it with a code, see below. A sign in with Google proves a `gmail.com` address, and one of a company whose mail runs at Google. The Mail page says how many of your players can get mails.

Below every mail of a template are two choices, they can't be taken out:

- **No more mails of this kind** stops this template for the player, also when you give it another name.
- **No more mails from this address** stops every template from this address. The button some mail apps show beside the sender does the same.

Each is a link to a page in the language of the browser, English or Turkish. Opening it changes nothing, a button there does, and the same page turns the mails on again. The codes a player asks for always come. The list of templates shows how many players turned one off.

Whether advertising may be sent to a player is your duty as the developer, and you need the consent the law asks for.

## Limits

| What | How much |
| --- | --- |
| Mails of your code to one player | 10 in 24 hours |
| Mails of your code in a minute | 10 for all games of a Solo account, 60 for each game with Studio and Live |
| Mails that wait, all games of the account | 1000 with Solo, 10,000 with Studio and Live |
| How long a mail of your code waits | 3 days, then it isn't sent |
| Share of the day | Mails of your code stop at 80 percent of what your provider takes in a day, the rest is for codes |
| A template | 30 parts, 20 parameters, 3 pictures with 300 KB together, a subject of 150 letters |
| Templates | 50 in a game |

There is no limit for a month, your provider decides that. When its server is away or refuses the login the address waits for 5 minutes, then longer up to an hour, and the mails wait with it. The page shows what the server said last.

## Codes for players

A player who forgot the password, proves the email or changes it gets a code of eight letters and digits by mail. It works the same each time: the call gives a **ticket** at once, the player types the code of the mail, and both go back together. Keep the ticket until then. Spaces and small letters in a code are fine.

The game needs a main address with a test that came through. The mail is in English or Turkish. The Web SDK takes the language of the browser and Godot the one of the device, Unity and the native SDK send it in English until you name another.

### A forgotten password

```gdscript
var asked = await ansekai.forgot_password("hero@example.com").done
var ticket = asked.body.ticket

# The player typed the code
var reset = await ansekai.reset_password(ticket, code, "a new password").done

if reset.ok:
	await ansekai.login("hero@example.com", "a new password").done
```

```csharp
var asked = await client.auth.forgot_password_async("hero@example.com", "en");
var ticket = asked.value;

// The player typed the code
var reset = await client.auth.reset_password_async(ticket, code, "a new password");

if (reset.ok)
{
    await client.auth.login_async("hero@example.com", "a new password");
}
```

```ts
const ticket = await ansekai.auth.forgotPassword("hero@example.com");

// The player typed the code
await ansekai.auth.resetPassword(ticket, code, "a new password");
await ansekai.auth.login("hero@example.com", "a new password");
```

```c
static void asked(void *user, const ansekai_result *result)
{
    if (!result->error)
        keep_ticket(result->body); /* {"ticket":"..."} */
}

ansekai_forgot_password(client, "hero@example.com", "en", asked, NULL);

/* The player typed the code, the body of the answer is {} */
ansekai_reset_password(client, ticket, code, "a new password", reset, NULL);
```

An email nobody has gets a ticket too, so nobody learns who plays. Say something like "If this email has an account, a code is on its way". A new password ends every session of the player and starts none: sign in with it. The email counts as proven after it.

### Prove the email

```gdscript
var asked = await ansekai.verify_email().done

# The player typed the code
var confirmed = await ansekai.confirm_email(asked.body.ticket, code).done

if confirmed.ok:
	print(ansekai.player().verified)   # true
```

```csharp
var asked = await client.auth.verify_email_async("en");

// The player typed the code
var confirmed = await client.auth.confirm_email_async(asked.value, code);

if (confirmed.ok)
{
    Debug.Log(confirmed.player.verified);   // true
}
```

```ts
const ticket = await ansekai.auth.verifyEmail();

// The player typed the code
const player = await ansekai.auth.confirmEmail(ticket, code);

console.log(player.verified); // true
```

```c
ansekai_verify_email(client, "en", asked, NULL); /* {"ticket":"..."} */

/* The player typed the code, the answer is {"player":{"verified":true, ...}} */
ansekai_confirm_email(client, ticket, code, NULL, confirmed, NULL);
```

The session goes on. The hook `player.verified` runs once the player proved the email with a code, with a new password too. An email Google proved runs no hook. When the player proved it on another device, `me` brings it here.

### Change the email

```gdscript
var change = await ansekai.change_email("new@example.com", password).done

# With currentCode the old address got a code of its own, the player types both
if change.ok:
	var old = old_code if change.body.currentCode else ""
	await ansekai.confirm_email(change.body.ticket, code, old).done
```

```csharp
var change = await client.auth.change_email_async("new@example.com", password, "en");

// With current_code the old address got a code of its own, the player types both
if (change.ok)
{
    await client.auth.confirm_email_async(change.value.ticket, code, change.value.current_code ? old_code : null);
}
```

```ts
const change = await ansekai.auth.changeEmail("new@example.com", password);

// With currentCode the old address got a code of its own, the player types both
await ansekai.auth.confirmEmail(change.ticket, code, change.currentCode ? oldCode : undefined);
```

```c
ansekai_change_email(client, "new@example.com", password, "en", asked, NULL); /* {"ticket":"...","currentCode":true} */

/* With currentCode the old address got a code of its own, the player types both. NULL without it */
ansekai_confirm_email(client, ticket, code, old_code, confirmed, NULL);
```

The password shows that it is the player who asks. One who only signs in with Google has none, the email has to be proven first then. The code goes to the new address, and a second one to the old address when that was proven. After the change this session goes on and every other one of the player ends.

For a player who lost the old mailbox you change the email yourself: **Change Email** in the menu of the player, under **Users** of Authentication.

### What a code can answer

| Code | Means |
| --- | --- |
| `mail_off` | The game has no main address with a test that came through, or its mail server is away for longer |
| `wrong_code` | The code is wrong, the player can type it again |
| `code_expired` | Five wrong codes, too late, used already, or the account changed since. Ask for a new one |
| `already_verified` | The email is proven, there is nothing to do |
| `verify_first` | An account without a password proves its email before it changes it |
| `no_email` | A guest has no email, `upgrade` gives it one |
| `invalid_email` | No email a mail can go to, or the one the player has already |
| `email_taken` | Another player of the game has the new email |
| `invalid_credentials` | The password for the change is wrong |

The mail says that its code works for 30 minutes. A player gets 3 mails of a kind in 10 minutes and 10 in a day. After that one an hour is left for a forgotten password. A call above that gives a ticket too and sends nothing: the code of the last mail opens it as long as that code works. All calls for codes, register and upgrade together answer one address 100 times an hour in a game, then `rate_limited`.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

-- Codes by mail and the proven email on the page of Authentication
UPDATE docs SET body = replace(replace(replace(body,
$old$
## Google

$old$,
$new$
## Codes by mail

With an address on the Mail page of the game, players get codes by mail: to set a forgotten password anew, to prove their email and to move to another one. `player.verified` is true once the email is proven, and only such players get mails of your code. [Mail](mail#codes-for-players) has the calls of every SDK.

```ts
const ticket = await ansekai.auth.forgotPassword("player@example.com");

await ansekai.auth.resetPassword(ticket, code, "a new password"); // The code of the mail
```

## Google

$new$),
$old$the password of the registration stops working and every session it opened is closed.$old$,
$new$the password of the registration stops working and every session it opened is closed. An email the player proved with a [code](mail#codes-for-players) only goes to a Google account when Google runs that mailbox, `gmail.com` or a company with its mail at Google. Any other gets `email_taken`.$new$),
$old$- **Reset sessions**: signs the player out on every device.$old$,
$new$- **Change email**: for a player who lost the mailbox. Every session of the player ends, a Google account no longer opens the account, and the player proves the new email again.
- **Reset sessions**: signs the player out on every device.$new$), updated_at = now()
WHERE slug = 'authentication';

-- The call, the hook and the node on the pages of server code
UPDATE docs SET body = replace(body,
$old$| `ansekai.rooms` | Opens [rooms](rooms) and sends players to them |$old$,
$new$| `ansekai.rooms` | Opens [rooms](rooms) and sends players to them |
| `ansekai.mail` | Sends a template of the [Mail](mail#from-luau) page to a player |$new$), updated_at = now()
WHERE slug = 'luau';

UPDATE docs SET body = replace(body,
$old$| `player.signed_in` | After a player signs in |$old$,
$new$| `player.signed_in` | After a player signs in |
| `player.verified` | After a player proves the email with a code, from then on it gets [mails](mail#from-luau) of your code |$new$), updated_at = now()
WHERE slug = 'plugins';

UPDATE docs SET body = replace(replace(body,
$old$the [Cache](cache), [rooms](rooms), [physics](physics)$old$,
$new$the [Cache](cache), [Mail](mail), [rooms](rooms), [physics](physics)$new$),
$old$
## Variables

$old$,
$new$
**Send mail** takes a template of the Mail page and has an input for each of its parameters, see [Mail](mail#from-kumi).

## Variables

$new$), updated_at = now()
WHERE slug = 'kumi';

-- The calls for codes on the page of each SDK
UPDATE docs SET body = replace(replace(body,
$old$| `auth.logout()` | Signs out,$old$,
$new$| `auth.forgotPassword(email, language)` | Mails a code to a player who forgot the password and gives a ticket, also for an email nobody has. The language is the one of the browser without it |
| `auth.resetPassword(ticket, code, password)` | Sets a new password with the ticket and the code of the mail, every session of the player ends |
| `auth.verifyEmail(language)` | Mails a code to the signed in player and gives a ticket for `confirmEmail` |
| `auth.changeEmail(email, password, language)` | Asks to move the account to another email and gives `{ ticket, currentCode }`. With `currentCode` the old address got a code too |
| `auth.confirmEmail(ticket, code, currentCode)` | Finishes either of the two and gives the player, `verified` is true then. See [Mail](mail#codes-for-players) |
| `auth.logout()` | Signs out,$new$),
$old$A browser can't open TCP or UDP sockets, so it stays on HTTP or moves to WebSocket.$old$,
$new$A browser can't open TCP or UDP sockets, so it stays on HTTP or moves to a WebSocket, or to WebTransport where the browser has it.$new$), updated_at = now()
WHERE slug = 'web-sdk';

UPDATE docs SET body = replace(body,
$old$| `player()` | The signed in player without asking the server, `null` when nobody is |$old$,
$new$| `forgot_password(email, language = "")`, `reset_password(ticket, code, password)` | A code by mail for a forgotten password, and the new password with it. `body.ticket` of the first goes to the second. The language is the one of the device without it, see [Mail](mail#codes-for-players) |
| `verify_email(language = "")`, `change_email(email, password, language = "")` | A code for the email the player has, or for another one. `body.ticket` goes to `confirm_email`, with `body.currentCode` the old address got a code too |
| `confirm_email(ticket, code, current_code = "")` | Finishes either of the two, `session_changed` comes with `ANSEKAI_UPGRADED` |
| `player()` | The signed in player without asking the server, `null` when nobody is. `verified` is true once the player proved the email |$new$), updated_at = now()
WHERE slug = 'godot-sdk';

UPDATE docs SET body = replace(replace(body,
$old$`error` and `player` (`id`, `email`, `is_guest`).$old$,
$new$`error` and `player` (`id`, `email`, `is_guest` and `verified`, true once the player proved the email).$new$),
$old$
### Data, Cache and Plugins

$old$,
$new$
Codes by mail are for a forgotten password, a proven email and another one, see [Mail](mail#codes-for-players):

```csharp
var asked = await client.auth.forgot_password_async(email, "en");                      // value is the ticket
var reset = await client.auth.reset_password_async(asked.value, code, "a new password"); // The code of the mail
```

`verify_email` and `change_email` ask the same way for the signed in player and `confirm_email` finishes both, `on_session` tells `Upgraded` then.

### Data, Cache and Plugins

$new$), updated_at = now()
WHERE slug = 'unity-sdk';

UPDATE docs SET body = replace(body,
$old$
### When the player changes

$old$,
$new$
### Codes by mail

```c
ansekai_forgot_password(client, "player@example.com", "en", asked, NULL);              /* {"ticket":"..."} */
ansekai_reset_password(client, ticket, code, "a new password", reset, NULL);           /* The code of the mail */
```

`ansekai_verify_email` and `ansekai_change_email` mail a code to the signed in player, `ansekai_confirm_email` finishes both and the session listener hears `ANSEKAI_UPGRADED`. A NULL language is English. [Mail](mail#codes-for-players) has all of them with their answers.

### When the player changes

$new$), updated_at = now()
WHERE slug = 'native-sdk';

UPDATE docs SET body = replace(replace(body,
$old$register and upgrade tell this to one address 100 times an hour in a game, then answer `rate_limited` |$old$,
$new$register, upgrade and the calls for codes by mail answer one address 100 times an hour in a game together, then `rate_limited` |
| `mail_off` | The game has no address on its [Mail](mail) page that can send codes |
| `wrong_code`, `code_expired` | The code of a mail is wrong, or its ticket is over after five wrong ones, too late or used, see [Mail](mail#what-a-code-can-answer) |
| `already_verified`, `verify_first`, `no_email` | The email is proven already, has to be proven first, or the player is a guest without one |$new$),
$old$| `invalid_credentials` | Wrong email or password |$old$,
$new$| `invalid_credentials` | Wrong email or password |
| `invalid_email`, `invalid_password` | No email, or a password under 8 or over 128 characters |$new$), updated_at = now()
WHERE slug = 'errors';

-- Mail among the modules, and its addresses in the plans
UPDATE docs SET body = replace(body,
$old$| Content | Texts in every language and remote config, changed without a new build |$old$,
$new$| Content | Texts in every language and remote config, changed without a new build |
| Mail | Mails you design, sent to players from your own address, and codes for a forgotten password |$new$), updated_at = now()
WHERE slug = 'introduction';

UPDATE docs SET body = replace(body,
$old$| Room regions | 1 | 3 | 10 |$old$,
$new$| Room regions | 1 | 3 | 10 |
| [Mail](mail) addresses in a game | 1 | 5 | 100 |$new$), updated_at = now()
WHERE slug = 'plans-and-billing';

-- The example of rooms for Unity sends once the room took the player, before that there is nobody who hears it
UPDATE docs SET body = replace(body,
$old$client.rooms.match("duel", matched =>
{
    var room = client.rooms.join(matched.value.id, change =>
    {
        if (change.type == RoomEventType.State) { /* room.state has it already */ }
        if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
    });

    room.send(JsonValue.make_object().set("hit", 10).set("at", JsonValue.of(new Vec3(4, 5, 6))), sent => { });
    room.input(JsonValue.make_object().set("move", 1));   // every frame, waits for nothing
});
```
$old$,
$new$Room room;

void Play()
{
    client.rooms.match("duel", matched =>
    {
        if (!matched.ok) { return; }

        room = client.rooms.join(matched.value.id, change =>
        {
            if (change.type == RoomEventType.Joined) { room.send(JsonValue.make_object().set("hit", 10).set("at", JsonValue.of(new Vec3(4, 5, 6)))); }
            if (change.type == RoomEventType.State) { /* room.state has it already */ }
            if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
        });
    });
}

void Update()
{
    if (room != null && room.joined) { room.input(JsonValue.make_object().set("move", 1)); }   // every frame, waits for nothing
}
```

`join` gives the room at once and its connection opens after that. Send from `Joined` on, `room.joined` is true from then until the room ends.
$new$), updated_at = now()
WHERE slug = 'unity-sdk';

-- A browser joins a room over WebTransport too
UPDATE docs SET body = replace(body,
$old$A room template picks its connection the same way, a browser always joins a room with a WebSocket.$old$,
$new$A room template picks its connection the same way. A browser joins over WebTransport when the template asks for it and the browser has it. It takes the WebSocket otherwise, for a template on TCP or UDP too and where UDP is blocked.$new$), updated_at = now()
WHERE slug = 'connections';

-- And the Unity page installs the first package with the codes by mail
UPDATE docs SET body = replace(body, '#upm/v1.4.2', '#upm/v1.5.0') WHERE slug = 'unity-sdk';
