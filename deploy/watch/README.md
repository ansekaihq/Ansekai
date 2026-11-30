# ansekai-watch

A server can't tell you that its own machine is down. This Worker runs on Cloudflare, away from every server: each minute it asks `/api/health` of the servers you list, and a server that fails three asks 20 seconds apart is down. You hear it on Telegram, Discord and by email when it starts, every half hour while it holds and once when the server answers again. A 503 counts as down too, with what fails: `database`, `scylla` or `disk`.

A server that hangs restarts by itself: systemd kills an `ansekai-backend` that stops answering its own `/api/health` for a minute (`WatchdogSec` in its service), and once it is up again the admins hear that it started after a crash.

## Setup

The free plan of Workers is enough. With Node.js on your computer:

```sh
cd deploy/watch
npx wrangler login
npx wrangler kv namespace create STATE   # Put the id it prints in wrangler.toml
```

In `wrangler.toml` set `SERVERS` to the main and every node, separated by commas. Then the secrets, at least one channel:

```sh
npx wrangler secret put TELEGRAM_TOKEN    # The token of a bot from @BotFather, the same one as on the admin side is fine
npx wrangler secret put TELEGRAM_CHAT     # The id of the chat the bot is in
npx wrangler secret put DISCORD_WEBHOOK   # Channel settings › Integrations › Webhooks › Copy webhook URL
npx wrangler deploy
```

Email goes through Cloudflare Email Routing: the domain of `EMAIL_FROM` must be on Cloudflare with Email Routing on, and `EMAIL_TO` a verified destination there. Uncomment the email lines of `wrangler.toml` and deploy again.

## Trying it

`npx wrangler dev --test-scheduled`, then `curl "http://localhost:8787/__scheduled?cron=*+*+*+*+*"` runs a minute at once. Put an address nobody answers on in `SERVERS` to see an alert come. `npx wrangler tail` shows the logs of the deployed Worker.

The tests need nothing but Node.js: `node --test`.
