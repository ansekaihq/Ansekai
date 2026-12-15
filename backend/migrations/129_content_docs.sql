-- The page of Content: texts in every language and remote config that a game changes without a new build
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('content', 'Content', 'Modules', 160, $doc$# Content

Texts in every language and values of remote config, written on the **Content** page of a game and published with one button. Players get a publish at their next start, without a new build of the game: fix a typo, add a language, turn an event on or change a price.

## On the panel

- **Languages** lists the languages of the game, one of them is the default. A code is like `en`, `tr` or `pt-BR`.
- **Texts** is a table with a row for each key and a column for each language. A cell saves when you leave it, an empty cell shows yellow. **Import CSV** takes a file whose first row is `key` and the languages, like `key,en,tr`; an empty cell of the file keeps what is there. **Export CSV** gives the same back for a translator.
- **Config** holds values of the types `bool`, `int`, `float`, `string` and `json`.
- **Publish** freezes the draft into a new version and makes it live. Edits stay in the draft until then. Any of the last 50 versions can be made live again, the draft keeps your newest edits.

A game holds up to 5000 texts of 4 KB each and 500 config values of 16 KB each, one language of a version is 2 MB at most.

## Languages

A player asks for the language of its device and gets the closest one the game has: the same language, then its base like `tr` for `tr-TR`, then any language of that base like `pt-BR` for `pt`, then the default one. A text missing in a language holds the one of the default language, so nothing shows empty.

## In the game

Load once at start, then read without waiting. Nobody has to be signed in.

```ts
await ansekai.content.load(); // The language of the browser, or load("tr")

title.textContent = ansekai.content.text("menu.play");
price.textContent = ansekai.content.text("shop.buy", { price: 120 }); // "Buy for {price}"
const gems = ansekai.content.config("shop.gems", 100);
```

```gdscript
await ansekai.load_content().done
$Play.text = ansekai.text("menu.play")
var gems: int = ansekai.config("shop.gems", 100)
```

```csharp
await client.content.load_device_language_async();
title.text = client.content.text("menu.play");
int gems = client.content.get_int("shop.gems", 100);
```

```c
ansekai_content(client, "tr-TR", loaded, NULL); /* body: {"version","language","texts","config"} */
```

`text` gives the key itself when the version doesn't have it, or a fallback you pass, so a game ships its own texts and still works before the first publish. A config value of another type than the fallback gives the fallback.

## Starts and offline

The device keeps the last version it got. The next start sends its tag and the server answers 304 with nothing more when the version is the same, so most starts are one small request. Without a connection the kept version comes back as if it was just loaded. A game that published nothing gets `no_content`, the SDKs then keep the texts of the game.

## Over HTTP

```
GET /api/content?language=tr-TR
X-Ansekai-Key: <game key>
If-None-Match: "<etag of the version you have>"
```

The answer is `{"version", "language", "texts", "config"}` with an `ETag`, or 304 when the tag is the live one.

## AI assistants

The MCP server has `read_content`, `save_content` and `publish_content`: an assistant can translate every text into a new language and publish it once you say so.
$doc$, true) ON CONFLICT (slug) DO NOTHING;

UPDATE docs SET body = replace(body,
    E'| list_players, read_data | Players and their data |',
    E'| list_players, read_data | Players and their data |\n| read_content, save_content, publish_content | Texts in every language and remote config, publishing asks you first |')
WHERE slug = 'ai-assistants';
