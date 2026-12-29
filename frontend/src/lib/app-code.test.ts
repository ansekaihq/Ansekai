import assert from "node:assert/strict";
import { beforeEach, test } from "node:test";

import { isSpent, secondsToNextCode, spendCode } from "./app-code.ts";

const kept = new Map<string, string>();

beforeEach(() => kept.clear());
Object.defineProperty(globalThis, "sessionStorage", { configurable: true, value: { getItem: (name: string) => kept.get(name) ?? null, setItem: (name: string, value: string) => void kept.set(name, value) } });

test("a code of the app that was used is known until the server forgets it", (context) => {
  context.mock.timers.enable({ apis: ["Date"], now: 1_000_000 });
  assert.equal(isSpent("123456"), false);
  spendCode("123 456");
  assert.equal(isSpent("123456"), true);
  assert.equal(isSpent("654321"), false);
  context.mock.timers.setTime(1_000_000 + 95_000);
  assert.equal(isSpent("123456"), false);
});

test("a recovery code is none of the app", () => {
  spendCode("abcd-efgh-1234");
  assert.equal(kept.size, 0);
});

test("the next code comes with the clock", () => {
  assert.equal(secondsToNextCode(0), 30);
  assert.equal(secondsToNextCode(29_999), 1);
  assert.equal(secondsToNextCode(30_000), 30);
});
