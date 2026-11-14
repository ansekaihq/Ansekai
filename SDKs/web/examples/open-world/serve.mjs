import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, join, normalize, sep } from "node:path";
import { fileURLToPath } from "node:url";

// The browser needs the game and the SDK from one address, so this serves the whole package, Three.js comes from a CDN
const root = fileURLToPath(new URL("../..", import.meta.url));
const port = Number(process.env.PORT ?? 5174);
const start = "/examples/open-world/";

const types = {
  ".html": "text/html; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8",
};

createServer(async (request, response) => {
  const path = decodeURIComponent(new URL(request.url, "http://localhost").pathname);

  if (path === "/") {
    response.writeHead(302, { Location: start }).end();
    return;
  }

  const file = normalize(join(root, path.endsWith("/") ? `${path}index.html` : path));

  // Only the site and the built SDK, never the rest of the disk
  const allowed = file.startsWith(join(root, "examples") + sep) || file.startsWith(join(root, "dist") + sep);

  try {
    if (!allowed) {
      throw new Error("outside");
    }

    const body = await readFile(file);

    response.writeHead(200, { "Content-Type": types[extname(file)] ?? "application/octet-stream" }).end(body);
  } catch {
    response.writeHead(404).end("Not found");
  }
}).listen(port, "127.0.0.1", () => {
  console.log(`http://127.0.0.1:${port}${start}`);
});
