// The Web SDK in Chromium joins a room over WebTransport: node webtransport_browser.cjs <chrome> <url> <game key> <email> <room>
// playwright-core comes from NODE_PATH, the SDK from SDKs/web/dist, it prints what the page saw as JSON
const fs = require("node:fs");
const path = require("node:path");
const { chromium } = require("playwright-core");

const [chrome, url, gameKey, email, roomId] = process.argv.slice(2);
const dist = path.join(__dirname, "..", "..", "..", "SDKs", "web", "dist");

(async () => {
  const browser = await chromium.launch({ executablePath: chrome });
  const page = await browser.newPage();

  // The page and the SDK come from the origin of the server, so its calls need no CORS
  await page.route(`${url}/sdk/**`, (route) => {
    const file = new URL(route.request().url()).pathname.slice("/sdk/".length);

    if (file === "index.html") {
      return route.fulfill({ contentType: "text/html", body: "<!doctype html><title>room</title>" });
    }

    return route.fulfill({ contentType: "text/javascript", body: fs.readFileSync(path.join(dist, path.normalize(file))) });
  });

  await page.goto(`${url}/sdk/index.html`);

  const seen = await page.evaluate(
    async ({ url, gameKey, email, roomId }) => {
      const { createClient } = await import("/sdk/index.js");
      const anteiku = createClient({ url, gameKey });
      const player = await anteiku.auth.login(email, "a good password");
      const room = await anteiku.rooms.join(roomId);
      const key = `players/${player.id}`;
      const until = (check) =>
        new Promise((resolve, reject) => {
          const started = Date.now();
          const look = () => (check() ? resolve(check()) : Date.now() - started > 5000 ? reject(new Error("waited too long")) : setTimeout(look, 10));

          look();
        });

      const first = await until(() => room.state.get(key));

      room.input({ damage: 10 });

      const hit = await until(() => (room.state.get(key)?.hp === 90 ? room.state.get(key) : null));
      const ping = await until(() => room.ping);

      // The Realtime Database asked for WebTransport, the first call over HTTP hears it and the next ones move
      await anteiku.realtime.get("nothing/here");
      await until(() => anteiku.protocolOf("realtime") === "webtransport");

      const node = await anteiku.realtime.get("nothing/here");

      return { protocol: room.protocol, modules: anteiku.protocolOf("realtime"), node, secure: isSecureContext, first, hit, ping, clock: room.serverTime() - Date.now() / 1000 };
    },
    { url, gameKey, email, roomId },
  );

  console.log(JSON.stringify(seen));
  await browser.close();
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
