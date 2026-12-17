// Starts the panel and tells every request which address it really came from
// The headers are always overwritten here, so a visitor can't claim to be this machine by sending them, and the backend believes them
// only with the secret install.sh wrote for this machine: next start or a proxy that passes headers on is a stranger to it

import { readFileSync } from "node:fs";
import { createServer } from "node:http";

import next from "next";

const dev = process.argv.includes("--dev");
const port = Number.parseInt(process.env.PORT ?? "3000", 10);
const hostname = process.env.HOSTNAME ?? "0.0.0.0";

// Behind nginx or another proxy on this machine every visitor looks local, so its address comes from the header it adds
const trustProxy = process.env.ANSEKAI_TRUST_PROXY === "true";

function loopback(address) {
  return address.startsWith("127.") || address === "::1" || address.startsWith("::ffff:127.");
}

function clientOf(request) {
  const socket = request.socket.remoteAddress ?? "";
  const forwarded = request.headers["x-forwarded-for"];

  if (trustProxy && loopback(socket) && typeof forwarded === "string" && forwarded.length > 0) {
    // The proxy appends the address it saw, anything before it came from the visitor
    return forwarded.split(",").at(-1).trim();
  }

  return socket;
}

// The settings of the last build, none before the first one
function readBuiltConfig() {
  try {
    return JSON.parse(readFileSync(new URL("./.next/required-server-files.json", import.meta.url), "utf8")).config;
  } catch {
    return null;
  }
}

// A release runs the standalone build: it has the settings the build used but not what reads next.config, so they are given here
const built = dev ? null : readBuiltConfig();

if (built) {
  process.env.__NEXT_PRIVATE_STANDALONE_CONFIG = JSON.stringify(built);
}

// Behind Caddy a production server takes the host of each request, given hostname and port it thinks the site is 127.0.0.1
// and fetches its own rewrites and redirects from there as if another site, which fails with EPROTO over https
const app = next(dev ? { dev, hostname, port } : { dev, ...(built ? { conf: built } : {}) });
const handle = app.getRequestHandler();

await app.prepare();

// Read when a request comes, Next loads the env files of a development server while it prepares
function name(request) {
  request.headers["x-ansekai-client"] = clientOf(request);
  request.headers["x-ansekai-frontend"] = process.env.ANSEKAI_FRONTEND_SECRET ?? "";
}

const server = createServer((request, response) => {
  name(request);
  handle(request, response);
});

// Hot reload of the development server talks over WebSocket, and a socket of the API goes through the same rewrite
if (dev) {
  const upgrade = app.getUpgradeHandler();

  server.on("upgrade", (request, socket, head) => {
    name(request);
    upgrade(request, socket, head);
  });
}

server.listen(port, hostname, () => {
  console.log(`> Ready on http://${hostname === "0.0.0.0" ? "localhost" : hostname}:${port}`);
});
