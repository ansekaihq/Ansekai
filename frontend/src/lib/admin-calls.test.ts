import assert from "node:assert/strict";
import { readdirSync, readFileSync } from "node:fs";
import { join, relative } from "node:path";
import { test } from "node:test";

// A request past the helper can't ask for the codes of a critical change, and doesn't notice that the hours of the session ended.
// So nothing on the admin side makes one of its own, and nothing outside of it knows the routes of the admin

const root = join(import.meta.dirname, "..");
const files = readdirSync(root, { recursive: true, encoding: "utf8" })
  .filter((file) => /\.(ts|tsx|js|jsx|mjs)$/.test(file) && !file.endsWith(".test.ts"))
  .map((file) => ({ file: relative(root, join(root, file)).replaceAll("\\", "/"), text: readFileSync(join(root, file), "utf8") }));

const admin = "app/[admin]/";
const helper = `${admin}change.ts`; // The only file that sends something
const asks = [helper, `${admin}admin-calls.tsx`, `${admin}confirm-change.tsx`, `${admin}unlock.tsx`]; // Those that open the side or carry the codes themselves
const onServer = "lib/site-fetch.ts"; // Pages ask for the state with it before anything of them is drawn

const requests = /\bfetch\b\s*(?:\(|[,;)=]|\.(?:call|apply|bind)\b)|\bXMLHttpRequest\b|\bsendBeacon\b|\bEventSource\b|\bWebSocket\b|\bWebTransport\b|["']use server["']|\baction=(?:"|\{?`|\{?")\/?api|\bimport\([^)]*(?:axios|ky|got)/;
const withoutComments = (text: string) => text.replace(/\/\*[\s\S]*?\*\//g, "").replace(/(^|[^:"'`])\/\/.*$/gm, "$1");

function lines(text: string, found: RegExp) {
  return withoutComments(text)
    .split("\n")
    .filter((line) => found.test(line))
    .map((line) => line.trim());
}

test("the check sees a request of its own", () => {
  for (const line of ['await fetch("/api/admin/users")', "const ask = window.fetch;", "new XMLHttpRequest()", 'navigator.sendBeacon("/api/admin/lock")', '<form action="/api/admin/lock" method="post">', '"use server";']) {
    assert.equal(lines(line, requests).length, 1, line);
  }

  for (const line of ['// fetch("/api/admin/users")', "admin.get<Answer>(`/api/admin/users`)", "const fetched = true;", "prefetch(one)"]) {
    assert.equal(lines(line, requests).length, 0, line);
  }

  assert.ok(files.filter(({ file }) => file.startsWith(admin)).length > 40 && files.some(({ file }) => file === helper));
});

test("every request of the admin side goes over the helper", () => {
  const past = files.filter(({ file }) => file.startsWith(admin) && file !== helper).flatMap(({ file, text }) => lines(text, requests).map((line) => `${file}: ${line}`));

  assert.deepEqual(past, [], "use get, poll, post or upload of useAdmin()");
});

test("only the dialogs send a change without its questions", () => {
  const past = files.filter(({ file, text }) => file.startsWith(admin) && !asks.includes(file) && lines(text, /\bsend(?:Change|Read)\b|\blockedState\b/).length > 0).map(({ file }) => file);

  assert.deepEqual(past, [], "use get, poll, post or upload of useAdmin()");
});

test("nothing outside of the admin side calls its routes", () => {
  const past = files.filter(({ file }) => !file.startsWith(admin) && file !== onServer).flatMap(({ file, text }) => lines(text, /\/api\/admin\b/).map((line) => `${file}: ${line}`));

  assert.deepEqual(past, [], "the admin side is in app/[admin]");
});
