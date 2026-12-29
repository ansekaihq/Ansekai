import assert from "node:assert/strict";
import { test } from "node:test";

import { shownInterval, type Intervals } from "./billing.ts";

test("a card shows an interval its plan is sold for", () => {
  const intervals: Intervals = { both: ["month", "year"], monthly: ["month"], yearly: ["year"] };

  assert.equal(shownInterval({ id: "both" }, "year", intervals), "year");
  assert.equal(shownInterval({ id: "monthly" }, "year", intervals), "month");
  assert.equal(shownInterval({ id: "yearly" }, "month", intervals), "year");
});

test("a plan nobody can buy anymore has its price a month", () => {
  assert.equal(shownInterval({ id: "stopped" }, "month", { both: ["month"] }), "month");
  assert.equal(shownInterval({ id: "stopped" }, "year", { both: ["month"] }), "month");
  assert.equal(shownInterval({ id: "stopped" }, "year", null), "year");
});
