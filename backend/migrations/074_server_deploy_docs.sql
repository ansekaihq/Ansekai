-- The deploy folder sets up a server, a proxy names the visitor to the server, WebTransport listens with the other ports of game clients
UPDATE docs SET body = replace(body, $old$Behind nginx or another proxy on the same machine, set `ANSEKAI_TRUST_PROXY=true` for the panel and Ansekai Docs, then the address the proxy adds to `X-Forwarded-For` counts. Set `ANSEKAI_SECURE_COOKIES=true` behind HTTPS.$old$, $new$Behind nginx or another proxy on the same machine, set `ANSEKAI_TRUST_PROXY=true` for the panel and Ansekai Docs, then the address the proxy adds to `X-Forwarded-For` counts. Set `ANSEKAI_SECURE_COOKIES=true` behind HTTPS.

A proxy that sends `/api` straight to the server, which a WebSocket needs, has to put the address of the visitor in `X-Ansekai-Client` and replace whatever the visitor sent there. The server takes that header only from this machine. Without it every player looks like the machine itself: they share one rate limit, address lists of a game can't tell them apart, and before the setup the site would open to everyone.

## On a server

The `deploy` folder of the repository sets up a whole server on Debian 13 or Ubuntu 26.04 with one command from your computer: the server, the panel, Ansekai Docs, PostgreSQL, a nightly copy of the database, and Caddy in front with a certificate from Let's Encrypt that the game ports share. Its README says how, and how to do the setup through an SSH tunnel.$new$), updated_at = now() WHERE slug = 'installing';

UPDATE docs SET body = replace(body, $old$| `ANSEKAI_LINK_ADDRESS` | `127.0.0.1` | Where TCP and UDP listen |$old$, $new$| `ANSEKAI_LINK_ADDRESS` | `127.0.0.1` | Where the ports of game clients listen: TLS, WebTransport, TCP and UDP. `0.0.0.0` opens them to everyone while the server itself stays on `ANSEKAI_ADDRESS` |$new$), updated_at = now() WHERE slug = 'configuration';
