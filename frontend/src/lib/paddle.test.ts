import assert from "node:assert/strict";
import { test } from "node:test";

// The script of Paddle opens the transaction the address names as soon as it runs, whichever page of the site it is. A link with the payment of somebody else in it
// must not get that far
test("a transaction in the address is gone before the script of Paddle comes in", async () => {
  const address = { href: "https://play.example.com/dashboard/balance?tab=add&_ptxn=txn_01somebodyelse#top" };
  const seen: string[] = [];

  Object.assign(globalThis, {
    window: { location: address, history: { replaceState: (_: unknown, __: string, next: URL) => (address.href = next.href) } },
    document: { createElement: () => ({}), head: { appendChild: () => seen.push(address.href) } },
  });

  const { inlineCheckout, loadPaddle } = await import("./paddle.ts");

  void loadPaddle("sandbox", "test_token").catch(() => {});
  assert.deepEqual(seen, ["https://play.example.com/dashboard/balance?tab=add#top"]);

  // Opened a second time with another link in the address, the script is there already
  address.href = "https://play.example.com/dashboard/plans/checkout?plan=studio&_ptxn=txn_01another";
  void loadPaddle("sandbox", "test_token").catch(() => {});
  assert.equal(address.href, "https://play.example.com/dashboard/plans/checkout?plan=studio");

  // Nobody changes the customer of a payment in the checkout
  assert.equal(inlineCheckout("frame").allowLogout, false);
});
