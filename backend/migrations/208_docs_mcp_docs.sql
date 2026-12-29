-- AI assistants: the docs have an address of their own that needs no account
UPDATE docs SET body = replace(body, $old$
## Connect

**Claude Code**

```sh
claude mcp add --transport http ansekai https://ansekai.dev/mcp
```
$old$, $new$
## Ask the docs

These docs have an address of their own, `https://ansekai.dev/mcp/docs`. It needs no account and no key: add it once and ask your assistant, it searches the docs and reads what answers you.

**Claude Code**

```sh
claude mcp add --transport http ansekai-docs https://ansekai.dev/mcp/docs
```

**Cursor**, in `~/.cursor/mcp.json`:

```json
{
  "mcpServers": {
    "ansekai-docs": { "url": "https://ansekai.dev/mcp/docs" }
  }
}
```

**VS Code**, in `.vscode/mcp.json`:

```json
{
  "servers": {
    "ansekai-docs": { "type": "http", "url": "https://ansekai.dev/mcp/docs" }
  }
}
```

Any other assistant that speaks MCP over HTTP takes the same address, without a sign in. Then ask in your own words, like "how do I save player data in Unity?".

It only has `search_docs` and `read_doc` and takes 60 calls a minute from one address. To let an assistant work on your games too, connect it like below, it reads the docs as well.

## Connect

**Claude Code**

```sh
claude mcp add --transport http ansekai https://ansekai.dev/mcp
```
$new$), updated_at = now() WHERE slug = 'ai-assistants';
