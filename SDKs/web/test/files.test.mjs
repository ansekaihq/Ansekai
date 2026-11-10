import assert from "node:assert/strict";
import { test } from "node:test";

import { createClient, memoryStorage } from "../dist/index.js";

// A server from before networks has no home to tell, the client stays where it was pointed
const alone = (fetch) => (url, init) => (String(url).endsWith("/api/network/home") ? Promise.resolve(new Response("{}", { status: 404 })) : fetch(url, init));

const session = { token: "abc", player: { id: "1", email: "hero@example.com" }, expiresAt: null };
const file = { id: "6f1c2a40-0000-4000-8000-000000000001", name: "save.bin", contentType: "application/octet-stream", size: 3, etag: "e", access: "private", ownerId: "1", createdAt: "", updatedAt: "" };

function client(answers) {
  const calls = [];

  const fetch = async (url, init) => {
    const address = new URL(url);
    const body = init.body;

    calls.push({ path: address.pathname, query: Object.fromEntries(address.searchParams), headers: init.headers, method: init.method, body });

    if (address.pathname === "/api/players/login") {
      return new Response(JSON.stringify(session));
    }

    const answer = answers[address.pathname] ?? {};

    return new Response(answer.raw ?? JSON.stringify(answer.body ?? {}), { status: answer.status ?? 200 });
  };

  return { anteiku: createClient({ url: "http://game.test/", gameKey: "key", storage: memoryStorage(), fetch: alone(fetch) }), calls };
}

test("an upload needs a player and sends the bytes as they are", async () => {
  const { anteiku, calls } = client({ "/api/storage/upload": { status: 201, body: { file } } });

  await assert.rejects(anteiku.storage.upload(new Uint8Array([1, 2, 3]), { name: "save.bin" }), { code: "not_signed_in" });
  assert.equal(calls.length, 0);

  await anteiku.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await anteiku.storage.upload(new Uint8Array([1, 2, 3]), { name: "save.bin", access: "public" }), file);
  assert.deepEqual(calls.at(-1).query, { name: "save.bin", access: "public" });
  assert.equal(calls.at(-1).headers.Authorization, "Bearer abc");
  assert.equal(calls.at(-1).headers["X-Anteiku-Key"], "key");
  assert.equal(calls.at(-1).headers["Content-Type"], "application/octet-stream");

  await anteiku.storage.upload("hello", { name: "note.txt" });
  assert.equal(calls.at(-1).headers["Content-Type"], "text/plain; charset=utf-8");

  await anteiku.storage.replace(file.id, new Blob(["x"], { type: "image/png" }));
  assert.deepEqual(calls.at(-1).query, { id: file.id, name: "" });
  assert.equal(calls.at(-1).headers["Content-Type"], "image/png");
});

test("a download gives bytes and asks for a range", async () => {
  const { anteiku, calls } = client({ "/api/storage/file": { raw: "hello" } });

  assert.equal(await anteiku.storage.text(file.id), "hello");
  assert.equal(calls.at(-1).query.id, file.id);
  assert.equal(calls.at(-1).headers.Authorization, undefined);

  await anteiku.auth.login("hero@example.com", "a good password");
  await anteiku.storage.download(file.id, { range: { offset: 10, length: 5 } });
  assert.equal(calls.at(-1).headers.Range, "bytes=10-14");
  assert.equal(calls.at(-1).headers.Authorization, "Bearer abc");
});

test("errors keep their codes, a missing file is null", async () => {
  const { anteiku } = client({ "/api/storage/file": { status: 404, body: { error: "file_not_found" } }, "/api/storage/info": { status: 404, body: { error: "file_not_found" } } });

  await assert.rejects(anteiku.storage.download(file.id), { code: "file_not_found", status: 404 });
  assert.equal(await anteiku.storage.info(file.id), null);
});

test("links carry the address of the server", async () => {
  const { anteiku, calls } = client({ "/api/storage/url": { body: { url: "/api/storage/file?id=1&expires=2&signature=3" } } });

  assert.equal(await anteiku.storage.url(file.id, { expiresIn: 60 }), "http://game.test/api/storage/file?id=1&expires=2&signature=3");
  assert.equal(JSON.parse(calls.at(-1).body).expiresIn, 60);
  assert.equal(anteiku.storage.publicUrl("abc"), "http://game.test/api/storage/file?id=abc&key=key");
});

test("changes need a player", async () => {
  const { anteiku, calls } = client({ "/api/storage/update": { body: { file } }, "/api/storage/list": { body: { files: [file], next: null } }, "/api/storage/upload": { status: 201, body: { file } } });

  await assert.rejects(anteiku.storage.delete(file.id), { code: "not_signed_in" });
  await anteiku.auth.login("hero@example.com", "a good password");

  assert.deepEqual(await anteiku.storage.update(file.id, { access: "players" }), file);
  assert.deepEqual(JSON.parse(calls.at(-1).body), { id: file.id, access: "players" });
  assert.deepEqual(await anteiku.storage.list({ limit: 10 }), { files: [file], next: null });

  await anteiku.storage.move(file.id, "levels/forest");
  assert.deepEqual(JSON.parse(calls.at(-1).body), { id: file.id, folder: "levels/forest" });

  await anteiku.storage.upload("x", { name: "a.txt", folder: "levels" });
  assert.equal(calls.at(-1).query.folder, "levels");
});
