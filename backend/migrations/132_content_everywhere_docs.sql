-- Content in every page that lists the modules, the SDKs and the codes, and the panel of Content as it is now
UPDATE docs SET body = replace(replace(body,
    'Ansekai is the backend of a multiplayer game: accounts, saves, a realtime database, files, a cache, server code in Luau and rooms that players join.',
    'Ansekai is the backend of a multiplayer game: accounts, saves, a realtime database, files, a cache, texts in every language and remote config, server code in Luau and rooms that players join.'),
    E'| Cache | Fast values in memory or on disk that may go away |\n',
    E'| Cache | Fast values in memory or on disk that may go away |\n| Content | Texts in every language and remote config, changed without a new build |\n')
WHERE slug = 'introduction';

UPDATE docs SET body = replace(body,
    E'| Cache | Fast values that may go away | [Cache](cache) |\n',
    E'| Cache | Fast values that may go away | [Cache](cache) |\n| Content | Texts in every language and remote config | [Content](content) |\n')
WHERE slug = 'how-it-works';

UPDATE docs SET body = replace(body,
    'accounts, saves, the Realtime Database, files, the cache, plugins and rooms.',
    'accounts, saves, the Realtime Database, files, the cache, content, plugins and rooms.')
WHERE slug = 'sdks';

UPDATE docs SET body = replace(body,
    E'| `cache_full` | The cache has no room left |\n',
    E'| `cache_full` | The cache has no room left |\n| `no_content` | The game published no texts or config yet, it shows the texts it ships with |\n')
WHERE slug = 'errors';

UPDATE docs SET body = replace(body, E'\n## Rooms\n', $md$
## Content

Texts in every language and remote config from the [Content](content) page of the panel. Load once at start, then read without waiting. The device keeps the last version: a start with nothing new is one small request, a start offline uses what it kept. Nobody has to be signed in.

```ts
await ansekai.content.load(); // The language of the browser, or load("tr")

title.textContent = ansekai.content.text("menu.play");
price.textContent = ansekai.content.text("shop.buy", { price: 120 }); // "Buy for {price}"

const gems = ansekai.content.config("shop.gems", 100);
const winter = ansekai.content.config("event.winter", false);
```

| Call | Does |
| --- | --- |
| `content.load(language)` | Gets the live version in that language: the same one, then its base like `tr` for `tr-TR`, then the default language of the game. `false` when the game published nothing and the device kept nothing |
| `content.text(key, params, fallback)` | A text, `{name}` in it takes `params.name`. A missing key gives `fallback`, or the key itself so it shows on screen |
| `content.has(key)` | Whether the version has the text |
| `content.config(key, fallback)` | A value of remote config, `fallback` when it is missing or of another type |
| `content.texts`, `content.configs` | Every text and every config value of the version |
| `content.language`, `content.version` | What was loaded |

A text missing in a language already holds the one of the default language.

## Rooms
$md$)
WHERE slug = 'web-sdk';

UPDATE docs SET body = replace(replace(body,
    E'| `cancel(request)` | Stops a call, it ends with `aborted` |\n',
    E'| `cancel(request)` | Stops a call, it ends with `aborted` |\n| `load_content(language = "")` | Gets the texts and remote config of the Content page, in the language of the device by default. `ok` is false with `no_content` while the game published nothing |\n| `text(key, params = {}, fallback = "")`, `has_text(key)` | A text, `{name}` in it takes `params.name`. A missing key gives the fallback, or the key itself |\n| `config(key, fallback)` | A value of remote config, the fallback when it is missing or of another type |\n| `get_content_language()`, `get_content_version()` | What was loaded |\n'),
    E'\n## Rooms\n', $md$
## Content

```gdscript
await ansekai.load_content().done
$Play.text = ansekai.text("menu.play")
$Price.text = ansekai.text("shop.buy", {"price": 120})
var gems: int = ansekai.config("shop.gems", 100)
var round_time: float = ansekai.config("match.round_seconds", 90.0)
```

The device keeps the last version in the session file: a start with nothing new is one small request, a start offline gets the kept one. A player gets its own language, then its base like `tr` for `tr_TR`, then the default one of the game, and a text missing in a language holds the default one. A float asked with a float fallback comes back a float even when it is whole. No player has to be signed in.

## Rooms
$md$)
WHERE slug = 'godot-sdk';

UPDATE docs SET body = replace(body, E'\n### Realtime Database\n', $md$
### Content

Texts in every language and remote config from the [Content](content) page. Load once at start, then read without waiting:

```csharp
await client.content.load_device_language_async(); // or load_async("tr")

title.text = client.content.text("menu.play");
price.text = client.content.text("shop.buy", new Dictionary<string, object> { ["price"] = 120 });
int gems = client.content.get_int("shop.gems", 100);
bool winter = client.content.get_bool("event.winter");
```

| Call | Does |
| --- | --- |
| `load(language, done)`, `load_async(language)` | Gets the live version in a language, `null` for the default one. The value is `false` with `no_content` while the game published nothing |
| `load_device_language(done)`, `load_device_language_async()` | The same in the language of the device |
| `text(key, parameters, fallback)`, `has(key)` | A text, `{name}` takes a parameter. A missing key gives the fallback or the key |
| `get_bool`, `get_int`, `get_long`, `get_float`, `get_double`, `get_string`, `get_json` | A value of remote config, the fallback when it is missing or of another type |
| `language`, `version` | What was loaded |

The device keeps the last version: a start with nothing new is one small request, a start offline gets the kept one. It works in WebGL builds too. No player has to be signed in.

### Realtime Database
$md$)
WHERE slug = 'unity-sdk';

UPDATE docs SET body = replace(body, E'\n### Files\n', $md$
### Texts and remote config

```c
static void loaded(void *user, const ansekai_result *result)
{
    /* {"version":3,"language":"tr","texts":{"menu.play":"Oyna"},"config":{"shop.gems":120}} */
    if (!result->error)
        read_content(result->body);
}

ansekai_content(client, "tr-TR", loaded, NULL);
```

`ansekai_content` gets what the [Content](content) page published: the same language, then its base like `tr` for `tr-TR`, then the default one of the game, and a text missing in a language holds the default one. A device language like `tr_TR` works too. The device keeps the last version in the session file, a start with nothing new is one small request and a start without a connection gets the kept version without an error. The error is `no_content` while the game published nothing. No player has to be signed in.

### Files
$md$)
WHERE slug = 'native-sdk';

-- The panel of Content: languages as chips, the table next to the default, filters, the first steps of an empty list and the versions
UPDATE docs SET body = replace(replace(replace(replace(body,
    E'- **Languages** lists the languages of the game, one of them is the default. A code is like `en`, `tr` or `pt-BR`.',
    E'- **Languages** shows every language of the game as a chip with its name and how much of it is translated, a full one is green. One of them is the default. Adding a language suggests common ones by name, any code like `en`, `tr` or `pt-BR` works. Pick a chip to translate it: a bar under the chips says how many texts it misses and makes it the default or removes it.'),
    E'- **Texts** is a table with a row for each key and a column for each language. A cell saves when you leave it, an empty cell shows yellow. **Import CSV** takes a file whose first row is `key` and the languages, like `key,en,tr`; an empty cell of the file keeps what is there. **Export CSV** gives the same back for a translator.',
    E'- **Texts** is a table with a row for each key, the default language and the language you picked side by side, so a game of many languages stays readable. **Every language at once** shows all of them, the key stays in sight while the table scrolls, and **Only missing** leaves the texts that still need a translation. A cell saves when you leave it, an empty cell shows yellow. **Import CSV** takes a file whose first row is `key` and the languages, like `key,en,tr`; an empty cell of the file keeps what is there and a new language in it is added. **Export CSV** gives the same back for a translator, and an empty list offers a sample file with the columns of the game.'),
    E'- **Config** holds values of the types `bool`, `int`, `float`, `string` and `json`.',
    E'- **Config** holds values of the types `bool`, `int`, `float`, `string` and `json`, a `bool` is a true or false switch. An empty list offers a few common ones to start with, like `event.winter` or `shop.gem_price`.'),
    E'A version that isn''t live can be deleted, its number is never used again.',
    E'A version that isn''t live can be deleted, its number is never used again. The panel shows the last five versions, the rest open with **Show all**.')
WHERE slug = 'content';
