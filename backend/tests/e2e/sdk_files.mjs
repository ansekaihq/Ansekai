// The Web SDK moves files on the road of the storage module, run by storage.py against a real server
// node sdk_files.mjs <url> <game key> <email> <protocol of storage>
import assert from "node:assert/strict";
import crypto from "node:crypto";

import { createClient, memoryStorage } from "../../../SDKs/web/dist/index.js";

const [url, gameKey, email, lane = "websocket"] = process.argv.slice(2);
const overHttp = [];

// Every request that goes over HTTP is written down, the bytes of a file on a road of their own never show up here
const fetch = (target, init) => {
  overHttp.push(new URL(target).pathname);
  return globalThis.fetch(target, init);
};

const ansekai = createClient({ url, gameKey, storage: memoryStorage(), fetch });

await ansekai.auth.register(email, "a good password");

// The first upload goes over HTTP, its answer names the road of files and the next ones go there
const small = await ansekai.storage.upload("hello", { name: "first.txt" });

assert.ok(overHttp.includes("/api/storage/upload"), "the first upload goes over HTTP");

for (let round = 0; round < 50 && ansekai.protocolOf("storage") !== lane; round++) {
  await new Promise((wait) => setTimeout(wait, 50));
}

assert.equal(ansekai.protocolOf("storage"), lane, `storage is on ${lane}`);
overHttp.length = 0;

const data = crypto.randomBytes(3 * 1024 * 1024 + 7);
const file = await ansekai.storage.upload(data, { name: "level.bin", folder: "levels" });

assert.equal(file.size, data.length);
assert.equal(file.folder, "levels");
assert.deepEqual(Buffer.from(await ansekai.storage.download(file.id)), data, "the same bytes come back");
assert.deepEqual(Buffer.from(await ansekai.storage.download(file.id, { range: { offset: 5, length: 4 } })), data.subarray(5, 9), "a part");

const replaced = await ansekai.storage.replace(small.id, "bye!");

assert.equal(replaced.id, small.id);
assert.equal(await ansekai.storage.text(small.id), "bye!");

await assert.rejects(ansekai.storage.download("00000000-0000-0000-0000-000000000000"), { code: "file_not_found", status: 404 });
await assert.rejects(ansekai.storage.upload(new Uint8Array(9000000), { name: "big.bin" }), { code: "file_too_large", status: 413 });

const stop = new AbortController();
const stopped = ansekai.storage.upload(data, { name: "stopped.bin", signal: stop.signal });

stop.abort();
await assert.rejects(stopped, { code: "aborted" });

assert.ok(!overHttp.some((path) => path === "/api/storage/upload" || path === "/api/storage/file"), `no bytes went over HTTP, got ${overHttp}`);

const names = (await ansekai.storage.list()).files.map((entry) => entry.name);

assert.ok(names.includes("level.bin") && !names.includes("stopped.bin"), `the files of the player, got ${names}`);
ansekai.close();
console.log("ok");
