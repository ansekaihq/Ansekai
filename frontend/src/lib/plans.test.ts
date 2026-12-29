import assert from "node:assert/strict";
import { test } from "node:test";

import { columnsFor, dollarsText, numberText, ownPlan, perksOf, runsText, sizeText, statsOf, type Plan, type PlanLimits } from "./plans.ts";

const megabyte = 1e6;
const gigabyte = 1e9;

const small: PlanLimits = {
  games: 1,
  storageBytes: gigabyte,
  loops: 1,
  tickRate: 5,
  runs: 1e6,
  maxFileBytes: 50 * megabyte,
  cacheMemoryBytes: megabyte,
  cacheDiskBytes: 50 * megabyte,
  rooms: 5,
  roomTickRate: 8,
  roomRegions: 1,
  includedCents: 200,
  mailAccounts: 1,
  mailsADay: 0,
};

const large: PlanLimits = {
  games: null,
  storageBytes: 500 * gigabyte,
  loops: 20,
  tickRate: 60,
  runs: 100e6,
  maxFileBytes: 5 * gigabyte,
  cacheMemoryBytes: 256 * megabyte,
  cacheDiskBytes: 5 * gigabyte,
  rooms: 1000,
  roomTickRate: 128,
  roomRegions: 10,
  includedCents: 7500,
  mailAccounts: null,
  mailsADay: 10000,
};

test("a small plan is told in the singular", () => {
  assert.deepEqual(perksOf({ limits: small }, "en"), [
    "1 game",
    "1 GB cloud saves",
    "1 MB cache in memory",
    "1 loop at 5 ticks a second",
    "5 rooms at 8 ticks a second",
    "Rooms in 1 region",
    "1 million plugin runs a month",
    "$2 of use included a month",
    "Files up to 50 MB",
    "Mails from 1 address of your own",
    "Every module, any connection",
  ]);
});

test("a large plan is told in Turkish", () => {
  assert.deepEqual(perksOf({ limits: large }, "tr"), [
    "Sınırsız oyun",
    "500 GB bulut kaydı",
    "Bellekte 256 MB önbellek",
    "Saniyede 60 tick ile 20 döngü",
    "Saniyede 128 tick ile 1000 oda",
    "10 bölgede oda",
    "Ayda 100 milyon plugin çalıştırma",
    "Ayda 75 $ kullanım dahil",
    "5 GB'a kadar dosya",
    "Oyun başına 100 adresten mail",
    "Tüm modüller, her bağlantı",
  ]);
});

test("mails a day only where an address of ours is there", () => {
  const line = "10,000 mails a day from an address of ours";

  assert.ok(perksOf({ limits: large }, "en", true).includes(line));
  assert.ok(!perksOf({ limits: large }, "en").includes(line));
  assert.ok(!perksOf({ limits: small }, "en", true).some((perk) => perk.includes("a day")));
});

test("the numbers of two plans stand in the same rows", () => {
  assert.deepEqual(
    statsOf({ limits: small }).map(({ label }) => label),
    statsOf({ limits: large }).map(({ label }) => label),
  );
  assert.deepEqual(
    statsOf({ limits: large }).map(({ value }) => value),
    ["No limit", "500 GB", "256 MB", "20 at 60/s", "100M", "$75"],
  );
});

test("numbers between the usual ones", () => {
  assert.equal(numberText(10000, "en"), "10,000");
  assert.equal(numberText(10000, "tr"), "10.000");
  assert.equal(sizeText(1.5e9, "tr"), "1,5 GB");
  assert.equal(sizeText(2e12, "en"), "2 TB");
  assert.equal(runsText(2.5e6, "en"), "2.5 million");
  assert.equal(runsText(500000, "tr"), "500.000");
  assert.equal(runsText(3e9, "tr"), "3 milyar");
  assert.equal(dollarsText(1250, "en"), "$12.50");
  assert.equal(dollarsText(1250, "tr"), "12,50 $");
});

test("the plan of an account is there before the server names it", () => {
  const sold = [{ id: "pro", name: "Pro", cents: 11900 }, { id: "max", name: "Max", cents: 20000 }] as Plan[];

  assert.deepEqual(ownPlan({ plan: "pro" }, sold), { id: "pro", name: "Pro", cents: 11900, dearer: true });
  assert.deepEqual(ownPlan({ plan: "old" }, []), { id: "old", name: "old", cents: 0, dearer: false });
  assert.equal(ownPlan({ plan: "pro", planInfo: { id: "pro", name: "Pro 2", cents: 1, dearer: false } }, sold).name, "Pro 2");
});

test("no lonely card at the side", () => {
  assert.deepEqual([1, 2, 3, 4, 5, 6, 7, 8].map(columnsFor), [1, 2, 3, 4, 3, 3, 4, 4]);
});

test("the limits of an own plan nobody can buy anymore come with the account", () => {
  const limits = { games: 3, loops: 2 } as Plan["limits"];
  const listed = { id: "pro", name: "Pro", cents: 11900, limits: { games: 9 } } as Plan;

  assert.equal(ownPlan({ plan: "old", planInfo: { id: "old", name: "Old", cents: 900, dearer: true, limits } }, [listed]).limits?.games, 3);
  assert.equal(ownPlan({ plan: "pro", planInfo: { id: "pro", name: "Pro", cents: 11900, dearer: false } }, [listed]).limits?.games, 9);
  assert.equal("limits" in ownPlan({ plan: "old", planInfo: { id: "old", name: "Old", cents: 900, dearer: true } }, [listed]), false);
});
