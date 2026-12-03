-- AI assistants get their page at the start: the MCP server, what it may do, and OAuth for any other program
INSERT INTO docs (slug, title, section, position, body, published) VALUES ('ai-assistants', 'AI assistants', 'Start', 25, $doc$# AI assistants

Ansekai has an MCP server at `https://ansekai.dev/mcp`. Connect your AI assistant once and it can find your games, read the docs, write Kumi server code, test it on the server and read the logs, while you stay in your editor.

The assistant signs in with your Ansekai account. You choose what it may do and which games it reaches, and you can take it back any time.

## Connect

**Claude Code**

```sh
claude mcp add --transport http ansekai https://ansekai.dev/mcp
```

Then run `/mcp` in Claude Code, pick `ansekai` and sign in.

**Cursor**, in `~/.cursor/mcp.json`:

```json
{
  "mcpServers": {
    "ansekai": { "url": "https://ansekai.dev/mcp" }
  }
}
```

**VS Code**, in `.vscode/mcp.json`:

```json
{
  "servers": {
    "ansekai": { "type": "http", "url": "https://ansekai.dev/mcp" }
  }
}
```

Any other assistant that speaks MCP over HTTP with OAuth connects with the same address.

The first time, your browser opens the Ansekai consent page. It shows the app, what it asks for and your games. Untick what it shouldn't do, pick some games or all of them, and allow it.

## What it may do

| Scope | What it allows |
| --- | --- |
| games:read | See your games and their settings |
| games:write | Create games and change their settings |
| code:read | Read Kumi plugins, loops and room templates |
| code:write | Write, save and test server code |
| code:publish | Put server code live, start and stop loops and rooms |
| code:delete | Delete server code |
| data:read | Read saved data, realtime data, cache and files |
| data:write | Change and delete data and files |
| players:read | See the players of your games |
| players:write | Delete players, reset their passwords and sign them out |
| metrics:read | See the metrics of your games |
| logs:read | Read the logs of server code |

An assistant never deletes a game, never sees its secrets or your account, and never reaches the admin of a server.

## Tools

| Tool | What it does |
| --- | --- |
| search_docs, read_doc | Search and read these docs |
| list_games, get_game, create_game | Your games and their settings |
| list_code, read_code | Plugins, loops and room templates with their versions |
| create_code, save_code | Write server code, it is saved but not live |
| test_code | Run a plugin or a loop once on the server and see what it returned, printed or failed with |
| publish_code, delete_code | Put code live or delete it |
| read_logs, get_metrics | What the code printed and how the game runs |
| list_players, read_data | Players and their data |
| call_api | Any other route of the panel API that your scopes allow |

An assistant only sees the tools of the scopes you gave it. Publishing and deleting are marked as actions that change your game, assistants ask you before they run them.

## Take it back

Your account page lists every connected app with what it may do and when it was last used. **Disconnect** ends its access at once. Changing your password ends every connected app too.

## OAuth for your own programs

The MCP server is one program of a general OAuth 2.1 server. A tool of your own can use it the same way:

| | |
| --- | --- |
| Metadata | `https://ansekai.dev/.well-known/oauth-authorization-server` |
| Register | `POST /oauth/register`, dynamic client registration (RFC 7591) |
| Authorize | `GET /oauth/authorize`, the authorization code flow with PKCE S256, which is required |
| Token | `POST /oauth/token`, for `authorization_code` and `refresh_token` |
| Revoke | `POST /oauth/revoke` |

An access token lasts an hour and goes in `Authorization: Bearer`. It reaches the routes of `/api/game` and `/api/games` that its scopes allow. A refresh token lasts 30 days and is replaced on every use; using an old one again ends every token of that sign in.

Redirect addresses must be `https`, a loopback address like `http://127.0.0.1:port/callback`, or the scheme of an app. A program without a secret proves itself with PKCE, one that registers with `client_secret_post` or `client_secret_basic` gets a secret once.

On your own server the address is your domain instead of `ansekai.dev`.
$doc$, true);
