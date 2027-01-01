import assert from "node:assert/strict";
import { test } from "node:test";

// A page of its own for every address, like a tab that was just opened
async function opened(href: string, referrer = "") {
  Object.assign(globalThis, { window: { location: { href, origin: new URL(href).origin } }, document: { referrer } });

  return (await import(`./came-from.ts?${Math.random()}`)) as typeof import("./came-from.ts");
}

test("the label of a link stays while the page lives, the first one counts", async () => {
  const { cameFrom } = await opened("https://example.com/guides/rooms?from=dev-forum&x=1");

  assert.equal(cameFrom(), "dev-forum");
  Object.assign(window.location, { href: "https://example.com/login?from=another" });
  assert.equal(cameFrom(), "dev-forum");
});

test("a page that opens in a tab of its own has it from the one before, another site has nothing to say", async () => {
  assert.equal((await opened("https://example.com/login", "https://example.com/?from=news")).cameFrom(), "news");
  assert.equal((await opened("https://example.com/login", "https://example.com.evil.example/?from=news")).cameFrom(), "");
  assert.equal((await opened("https://example.com/login", "https://other.example/?from=news")).cameFrom(), "");
});

test("only small letters, digits and minus are a label", async () => {
  for (const wrong of ["", "News", "a b", "<b>x</b>", "a".repeat(33), "ş", "a_b", "%00", "a%0Ab", "a%0A"]) {
    assert.equal((await opened(`https://example.com/?from=${wrong}`)).cameFrom(), "", wrong);
  }
});
