import type { Language } from "@/lib/i18n";

// The plans come from the server, only the free one has a fixed id. What a plan gives is written from its limits, so no text can tell another number than the server holds

export type PlanLimits = {
  games: number | null; // Null means no limit
  storageBytes: number;
  loops: number;
  tickRate: number;
  runs: number; // Plugin runs a month
  maxFileBytes: number;
  cacheMemoryBytes: number;
  cacheDiskBytes: number;
  rooms: number;
  roomTickRate: number;
  roomRegions: number;
  includedCents: number;
  mailAccounts: number | null; // For one game, null means as many as the server connects at all
  mailsADay: number; // From an address of ours, 0 sends only tests
};

export type Plan = {
  id: string;
  name: string;
  note: Record<Language, string>;
  cents: number; // A month
  featured: boolean;
  sold: boolean;
  limits: PlanLimits;
};

// What an account hears of its own plan, also when nobody can buy it anymore. A server that is updated a moment later than the panel says no limits yet
export type OwnPlan = Pick<Plan, "id" | "name" | "cents"> & { dearer: boolean; limits?: PlanLimits };

// The free plan is always there under this id
export const freePlan = "solo";

// What the server connects for a game whose plan has no number
const mostMailAccounts = 100;

const locales: Record<Language, string> = { en: "en-US", tr: "tr-TR" };

// Four digits stay together like 1000, longer numbers get their signs
export function numberText(value: number, language: Language) {
  return new Intl.NumberFormat(locales[language], { useGrouping: "min2", maximumFractionDigits: 2 }).format(value);
}

// Plans count in thousands: a gigabyte is a thousand megabytes
export function sizeText(value: number, language: Language) {
  const [unit, size] = value >= 1e12 ? (["TB", 1e12] as const) : value >= 1e9 ? (["GB", 1e9] as const) : (["MB", 1e6] as const);

  return `${numberText(value / size, language)} ${unit}`;
}

export function dollarsText(cents: number, language: Language) {
  const amount = new Intl.NumberFormat(locales[language], { minimumFractionDigits: cents % 100 === 0 ? 0 : 2, maximumFractionDigits: 2 }).format(cents / 100);

  return language === "tr" ? `${amount} $` : `$${amount}`;
}

export function runsText(value: number, language: Language) {
  const words = language === "tr" ? { million: "milyon", billion: "milyar" } : { million: "million", billion: "billion" };

  return value >= 1e9 ? `${numberText(value / 1e9, language)} ${words.billion}` : value >= 1e6 ? `${numberText(value / 1e6, language)} ${words.million}` : numberText(value, language);
}

// What a plan gives, a line for each limit that says something. Mails a day only stand there where games can write from an address of ours
export function perksOf({ limits }: Pick<Plan, "limits">, language: Language, mails = false): string[] {
  const n = (value: number) => numberText(value, language);
  const accounts = limits.mailAccounts ?? mostMailAccounts;

  if (language === "tr") {
    return [
      limits.games === null ? "Sınırsız oyun" : `${n(limits.games)} oyun`,
      `${sizeText(limits.storageBytes, language)} bulut kaydı`,
      `Bellekte ${sizeText(limits.cacheMemoryBytes, language)} önbellek`,
      `Saniyede ${n(limits.tickRate)} tick ile ${n(limits.loops)} döngü`,
      `Saniyede ${n(limits.roomTickRate)} tick ile ${n(limits.rooms)} oda`,
      `${n(limits.roomRegions)} bölgede oda`,
      `Ayda ${runsText(limits.runs, language)} plugin çalıştırma`,
      `Ayda ${dollarsText(limits.includedCents, language)} kullanım dahil`,
      `${sizeText(limits.maxFileBytes, language)}'a kadar dosya`,
      ...(accounts === 0 ? [] : [accounts === 1 ? "Sana ait 1 adresten mail" : `Oyun başına ${n(accounts)} adresten mail`]),
      ...(mails && limits.mailsADay > 0 ? [`Bizim bir adresimizden günde ${limits.mailsADay.toLocaleString(locales[language])} mail`] : []),
      "Tüm modüller, her bağlantı",
    ];
  }

  const many = (count: number, one: string, more: string) => `${n(count)} ${count === 1 ? one : more}`;

  return [
    limits.games === null ? "Unlimited games" : many(limits.games, "game", "games"),
    `${sizeText(limits.storageBytes, language)} cloud saves`,
    `${sizeText(limits.cacheMemoryBytes, language)} cache in memory`,
    `${many(limits.loops, "loop", "loops")} at ${many(limits.tickRate, "tick", "ticks")} a second`,
    `${many(limits.rooms, "room", "rooms")} at ${many(limits.roomTickRate, "tick", "ticks")} a second`,
    `Rooms in ${many(limits.roomRegions, "region", "regions")}`,
    `${runsText(limits.runs, language)} plugin runs a month`,
    `${dollarsText(limits.includedCents, language)} of use included a month`,
    `Files up to ${sizeText(limits.maxFileBytes, language)}`,
    ...(accounts === 0 ? [] : [accounts === 1 ? "Mails from 1 address of your own" : `Mails from ${n(accounts)} addresses a game`]),
    ...(mails && limits.mailsADay > 0 ? [`${limits.mailsADay.toLocaleString(locales[language])} mails a day from an address of ours`] : []),
    "Every module, any connection",
  ];
}

function shortText(value: number) {
  return value >= 1e9 ? `${numberText(value / 1e9, "en")}B` : value >= 1e6 ? `${numberText(value / 1e6, "en")}M` : value >= 1e3 ? `${numberText(value / 1e3, "en")}K` : String(value);
}

// The same in numbers, the payment page shows two plans beside each other like stats after a level up. Every plan has the same rows in the same order
export function statsOf({ limits }: Pick<Plan, "limits">): { label: string; value: string }[] {
  return [
    { label: "Games", value: limits.games === null ? "No limit" : numberText(limits.games, "en") },
    { label: "Cloud saves", value: sizeText(limits.storageBytes, "en") },
    { label: "Cache in memory", value: sizeText(limits.cacheMemoryBytes, "en") },
    { label: "Loops", value: `${numberText(limits.loops, "en")} at ${limits.tickRate}/s` },
    { label: "Plugin runs a month", value: shortText(limits.runs) },
    { label: "Use included a month", value: dollarsText(limits.includedCents, "en") },
  ];
}

export function byPrice<One extends Pick<Plan, "id" | "cents">>(plans: One[]): One[] {
  return [...plans].sort((a, b) => a.cents - b.cents || a.id.localeCompare(b.id));
}

// The name of a plan. One nobody has anymore can still stand in an old request or gift, then its id says which it was
export function planName(plans: Pick<Plan, "id" | "name">[], id: string) {
  return plans.find((plan) => plan.id === id)?.name ?? id;
}

// The plan of an account. A server that is updated a moment later than the panel doesn't name it yet, then the list of the site does
export function ownPlan(user: { plan: string; planInfo?: OwnPlan | null }, sold: Plan[] = []): OwnPlan {
  const listed = sold.find((plan) => plan.id === user.plan);
  const limits = user.planInfo?.limits ?? listed?.limits;
  const cents = listed?.cents ?? 0;

  return { ...(user.planInfo ?? { id: user.plan, name: listed?.name ?? user.plan, cents, dearer: sold.some((plan) => plan.cents > cents) }), ...(limits ? { limits } : {}) };
}

// How many cards stand in a row, so two, four or eight plans leave no lonely card at the side
export function columnsFor(count: number) {
  return count <= 4 ? Math.max(count, 1) : count <= 6 ? 3 : 4;
}
