import type { Dictionary, Language } from "@/lib/i18n";
import { dollarsText, numberText, sizeText, type Plan, type PlanLimits } from "@/lib/plans";

// A plan while the admin types it: every number as text in the unit a person thinks in, and what is wrong with it

export type PlanWords = Dictionary["admin"]["planWords"];
export type Environment = "production" | "sandbox";
export type Interval = "month" | "year";
export type Trial = { interval: string; frequency: number };

// A price of Paddle the plan is sold for. Again is the code of the same price without its trial. What it costs is null until the server asked Paddle once,
// like for a moment after the codes of an env file were taken over
export type Price = { id: string; again: string; cents: number | null; currency: string | null; trial: Trial | null };

export type AdminPlan = Plan & {
  stoppedAt: string | null;
  used: boolean; // Somebody has or had it, its limits and its price stay
  accounts: number;
  subscriptions: number;
  budgets: { loopMs: number; roomMs: number };
  prices: Record<Environment, Record<Interval, Price | null>>;
  trial: boolean;
};

// The revision is the state an admin decides on: a critical change carries it, and isn't done when the plans moved since
export type PlansAnswer = { plans: AdminPlan[]; keys: Record<Environment, boolean>; environment: Environment; most: number; revision: string };

export const environments: Environment[] = ["production", "sandbox"];

// The four codes of an environment, the second of a pair is the same price without a trial
export const places = ["month", "monthAgain", "year", "yearAgain"] as const;

export type Place = (typeof places)[number];
export type Codes = Record<Place, string>;

export type SizeField = "storageBytes" | "maxFileBytes" | "cacheMemoryBytes" | "cacheDiskBytes";
export type NumberField = Exclude<keyof PlanLimits, never> | "cents" | "loopMs" | "roomMs";
export type Unit = "MB" | "GB" | "TB";

export type Draft = {
  id: string;
  name: string;
  noteEn: string;
  noteTr: string;
  featured: boolean;
  sold: boolean; // Only a new plan is saved with it, the switch of an old one works at once
  numbers: Record<NumberField, string>;
  units: Record<SizeField, Unit>;
  codes: Record<Environment, Codes>;
};

export type Wrong = Partial<Record<NumberField | "id" | "name" | "noteEn" | "noteTr", string>>;

const unitSize: Record<Unit, number> = { MB: 1e6, GB: 1e9, TB: 1e12 };
export const sizeFields: SizeField[] = ["storageBytes", "maxFileBytes", "cacheMemoryBytes", "cacheDiskBytes"];
const limitFields: (keyof PlanLimits)[] = ["games", "storageBytes", "loops", "tickRate", "runs", "maxFileBytes", "cacheMemoryBytes", "cacheDiskBytes", "rooms", "roomTickRate", "roomRegions", "includedCents", "mailAccounts", "mailsADay"];
const roomTicks = [1, 2, 4, 8, 16, 32, 64, 128];

// What the server takes. It has the last word, these only save the admin from giving the codes for a number that is refused
const ranges: Record<NumberField, [number, number]> = {
  cents: [100, 1000000],
  games: [1, 1000],
  storageBytes: [1e6, 1e15],
  maxFileBytes: [1e6, 50e9],
  cacheMemoryBytes: [1e6, 256e6],
  cacheDiskBytes: [1e6, 1e15],
  includedCents: [200, 1000000],
  loops: [1, 50],
  tickRate: [1, 60],
  loopMs: [10, 1000],
  runs: [1e6, 1e12], // Like the use included, never below solo
  rooms: [1, 10000],
  roomTickRate: [1, 128],
  roomMs: [100, 4000],
  roomRegions: [1, 100],
  mailAccounts: [1, 100],
  mailsADay: [0, 10000],
};

const isSize = (field: NumberField): field is SizeField => (sizeFields as string[]).includes(field);
const mayBeEmpty = (field: NumberField) => field === "games" || field === "mailAccounts";

// How much one of the unit is that stands behind the field
function scaleOf(field: NumberField, units: Draft["units"]) {
  return isSize(field) ? unitSize[units[field]] : field === "cents" || field === "includedCents" ? 100 : field === "runs" ? 1e6 : 1;
}

// The largest unit that says the size with two digits after the point at most
function unitOf(bytes: number): Unit {
  return (["TB", "GB"] as const).find((unit) => bytes >= unitSize[unit] && Number.isInteger((bytes * 100) / unitSize[unit])) ?? "MB";
}

// 3000, 3.000 and 3,000 are the same number, 1.5 and 1,5 as well
function numberOf(text: string) {
  const plain = text.replace(/\s/g, "");

  if (/^\d{1,3}([.,]\d{3})+$/.test(plain)) {
    return Number(plain.replace(/[.,]/g, ""));
  }

  return /^\d+([.,]\d+)?$/.test(plain) ? Number(plain.replace(",", ".")) : NaN;
}

const noCodes = (): Codes => ({ month: "", monthAgain: "", year: "", yearAgain: "" });

export function codesOf(prices: Record<Interval, Price | null> | undefined): Codes {
  return { month: prices?.month?.id ?? "", monthAgain: prices?.month?.again ?? "", year: prices?.year?.id ?? "", yearAgain: prices?.year?.again ?? "" };
}

export function draftOf(plan: AdminPlan): Draft {
  const units = Object.fromEntries(sizeFields.map((field) => [field, unitOf(plan.limits[field])])) as Draft["units"];
  const values: Record<NumberField, number | null> = { ...plan.limits, cents: plan.cents, ...plan.budgets };
  const numbers = Object.fromEntries((Object.keys(ranges) as NumberField[]).map((field) => [field, values[field] === null || values[field] === undefined ? "" : String(values[field] / scaleOf(field, units))])) as Draft["numbers"];

  return {
    id: plan.id,
    name: plan.name,
    noteEn: plan.note?.en ?? "",
    noteTr: plan.note?.tr ?? "",
    featured: plan.featured,
    sold: plan.sold,
    numbers,
    units,
    codes: { production: codesOf(plan.prices?.production), sandbox: codesOf(plan.prices?.sandbox) },
  };
}

// A copy has the limits of its plan, everything that belongs to one plan alone is typed anew
export function copyOf(plan: AdminPlan): Draft {
  const draft = draftOf(plan);

  return { ...draft, id: "", name: "", noteEn: "", noteTr: "", featured: false, sold: false, numbers: { ...draft.numbers, cents: "" }, codes: { production: noCodes(), sandbox: noCodes() } };
}

/** What was typed, on a plan that changed meanwhile: every field nobody touched follows the plan, the others stay as they were typed. */
export function moved(draft: Draft, before: Draft, now: Draft): Draft {
  const follow = <Part extends Record<string, unknown>>(typed: Part, old: Part, next: Part) => Object.fromEntries(Object.keys(typed).map((field) => [field, typed[field] === old[field] ? next[field] : typed[field]])) as Part;
  const { numbers, units, codes, ...words } = draft;
  const size = (field: string) => (sizeFields as string[]).includes(field);
  // A size and its unit are one thing
  const untouched = (field: NumberField) => numbers[field] === before.numbers[field] && (!size(field) || units[field as SizeField] === before.units[field as SizeField]);

  return {
    ...follow(words, before, now),
    numbers: Object.fromEntries((Object.keys(numbers) as NumberField[]).map((field) => [field, untouched(field) ? now.numbers[field] : numbers[field]])) as Draft["numbers"],
    units: Object.fromEntries(sizeFields.map((field) => [field, untouched(field) ? now.units[field] : units[field]])) as Draft["units"],
    codes: { production: follow(codes.production, before.codes.production, now.codes.production), sandbox: follow(codes.sandbox, before.codes.sandbox, now.codes.sandbox) },
  };
}

// The short name a name suggests: Indie Plus is indie-plus
export function idOf(name: string) {
  return name
    .toLowerCase()
    .replace(/ı/g, "i")
    .normalize("NFD")
    .replace(/[\u0300-\u036f]/g, "")
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^[^a-z]+|-+$/g, "")
    .slice(0, 24)
    .replace(/-+$/, "");
}

// The number of a field as the server counts it. Null is no limit, NaN is no number
function valueOf(draft: Draft, field: NumberField): number | null {
  const text = draft.numbers[field].trim();

  return text === "" && mayBeEmpty(field) ? null : Math.round(numberOf(text) * scaleOf(field, draft.units));
}

export const centsOfDraft = (draft: Draft) => valueOf(draft, "cents") ?? NaN;

export function limitsOf(draft: Draft): PlanLimits {
  return Object.fromEntries(limitFields.map((field) => [field, valueOf(draft, field)])) as PlanLimits;
}

export const budgetsOf = (draft: Draft) => ({ loopMs: valueOf(draft, "loopMs"), roomMs: valueOf(draft, "roomMs") });

function rangeText(field: NumberField, words: PlanWords, language: Language) {
  const say = (value: number) =>
    isSize(field) ? sizeText(value, language) : field === "cents" || field === "includedCents" ? dollarsText(value, language) : numberText(value / scaleOf(field, { storageBytes: "MB", maxFileBytes: "MB", cacheMemoryBytes: "MB", cacheDiskBytes: "MB" }), language);
  const [least, most] = ranges[field];

  return (mayBeEmpty(field) ? words.orNoLimit : words.range).replace("{least}", say(least)).replace("{most}", say(most));
}

/** What is wrong with the words and numbers, a line for each field. Fields that can't change anymore are never wrong. */
export function wrongIn(draft: Draft, fresh: boolean, numbers: boolean, taken: string[], words: PlanWords, language: Language): Wrong {
  const wrong: Wrong = {};

  if (!/^[\p{L}\p{N}][\p{L}\p{N} +-]{0,22}[\p{L}\p{N}+]$/u.test(draft.name.trim())) {
    wrong.name = words.errors.invalid_name;
  } else if (taken.some((name) => name.toLowerCase() === draft.name.trim().toLowerCase())) {
    wrong.name = words.errors.name_taken;
  }

  if (fresh && (!/^[a-z][a-z0-9-]{1,23}$/.test(draft.id) || draft.id === "unlimited")) {
    wrong.id = words.errors.invalid_id;
  }

  for (const note of ["noteEn", "noteTr"] as const) {
    if (draft[note].trim().length > 80) {
      wrong[note] = words.errors.invalid_note;
    }
  }

  if (!numbers) {
    return wrong;
  }

  for (const field of Object.keys(ranges) as NumberField[]) {
    const value = valueOf(draft, field);
    const [least, most] = ranges[field];

    if (value !== null && !(value >= least && value <= most)) {
      wrong[field] = field === "roomTickRate" ? words.powers.replace("{list}", roomTicks.join(", ")) : rangeText(field, words, language);
    } else if (field === "roomTickRate" && !roomTicks.includes(value ?? 0)) {
      wrong[field] = words.powers.replace("{list}", roomTicks.join(", "));
    }
  }

  // Both lie in the cloud saves
  const storage = valueOf(draft, "storageBytes") ?? 0;

  for (const field of ["maxFileBytes", "cacheDiskBytes"] as const) {
    if (!wrong[field] && !wrong.storageBytes && (valueOf(draft, field) ?? 0) > storage) {
      wrong[field] = words.fileInSaves;
    }
  }

  return wrong;
}

export type Changes = { words: boolean; numbers: boolean; codes: Record<Environment, boolean> };

/** What differs from the plan as it is kept. The words need no codes, the numbers and the codes of Paddle go in one save. */
export function changesIn(draft: Draft, kept: Draft): Changes {
  const values = (one: Draft) => JSON.stringify([limitsOf(one), centsOfDraft(one), budgetsOf(one)]);
  const codes = (one: Draft, environment: Environment) => places.map((place) => one.codes[environment][place].trim()).join(" ");

  return {
    words: draft.name.trim() !== kept.name || draft.noteEn.trim() !== kept.noteEn || draft.noteTr.trim() !== kept.noteTr || draft.featured !== kept.featured,
    numbers: values(draft) !== values(kept),
    codes: { production: codes(draft, "production") !== codes(kept, "production"), sandbox: codes(draft, "sandbox") !== codes(kept, "sandbox") },
  };
}

// The codes of an environment as the server takes them, an interval without a code isn't sold there
export function pricesOf(codes: Codes): Record<Interval, { id: string; again: string } | null> {
  const pair = (id: string, again: string) => (id.trim() ? { id: id.trim(), again: again.trim() } : null);

  return { month: pair(codes.month, codes.monthAgain), year: pair(codes.year, codes.yearAgain) };
}

export const hasCodes = (codes: Codes) => places.some((place) => codes[place].trim() !== "");
