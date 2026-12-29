import { bytes } from "@/lib/format";

type Code = { cpuSeconds: number; cpuDollars: number; megabyteMinutes: number; memoryDollars: number; countDollars: number; dollars: number };
type Ticks = Code & { ticks: number };

export type Services = {
  rooms?: Ticks;
  plugins?: Code & { runs: number; paidRuns: number };
  realtime?: { readBytes: number; readDollars: number; writeBytes: number; writeDollars: number; dollars: number };
  files?: { downloadBytes: number; dollars: number };
  loops?: Ticks;
  mails?: { count: number; dollars: number }; // Over an address of ours
  mixed?: Ticks; // Loops and rooms from before they were counted apart
};

export type ServiceId = keyof Services;

export type CostsGame = {
  id: string;
  name: string;
  region: string;
  deleted: boolean;
  dollars: number;
  undatedDollars: number; // Used before days were counted, no column has it
  services: Services;
  days: [day: number, ...dollars: number[]][]; // The dollars in the order of dated
};

export type Costs = {
  month: string; // Like 2026-12, in UTC
  months: string[]; // The ones to pick from, the newest first
  days: number;
  today: number | null; // Only in the month that runs
  dollars: number;
  estimatedDollars: number | null;
  free: boolean; // Payments are off, nothing of it is charged
  plan: { creditDollars: number; usedDollars: number; freeDollars: number } | null; // Only in the month that runs, once payments are on
  games: CostsGame[];
  silent: string[]; // Regions that didn't answer
};

// The colors hold for people who see some of them alike, a service keeps its own everywhere
export const services: { id: ServiceId; name: string; color: string }[] = [
  { id: "rooms", name: "Rooms", color: "#5b4bff" },
  { id: "plugins", name: "Plugins", color: "#f47230" },
  { id: "realtime", name: "Realtime Database", color: "#00b894" },
  { id: "files", name: "File downloads", color: "#f2a600" },
  { id: "loops", name: "Loops", color: "#ee7fac" },
  { id: "mails", name: "Mails", color: "#9a5b13" },
  { id: "mixed", name: "Loops and rooms", color: "#8d899a" },
];

// The services that have days, in the order the server sends them
export const dated = services.slice(0, 6);

export function costOf(game: CostsGame, service: ServiceId) {
  return game.services[service]?.dollars ?? 0;
}

// The first letter of a game for its badge, whole when it is an emoji
export function letterOf(name: string) {
  return ([...name][0] ?? "").toUpperCase();
}

export function sumOf(values: number[]) {
  return values.reduce((sum, value) => sum + value, 0);
}

export function usd(value: number) {
  return value > 0 && value < 0.01 ? "< $0.01" : `$${value.toLocaleString("en-US", { minimumFractionDigits: 2, maximumFractionDigits: 2 })}`;
}

export function monthName(month: string, form: "long" | "short" = "long") {
  return new Date(`${month}-01T00:00:00Z`).toLocaleDateString("en-US", { month: form, year: "numeric", timeZone: "UTC" });
}

export function monthOnly(month: string, form: "long" | "short" = "long") {
  return new Date(`${month}-01T00:00:00Z`).toLocaleDateString("en-US", { month: form, timeZone: "UTC" });
}

function amount(value: number) {
  if (value >= 100) {
    return Math.round(value).toLocaleString("en-US");
  }

  return value >= 0.1 ? value.toFixed(value >= 10 ? 0 : 1).replace(/\.0$/, "") : value > 0 ? "< 0.1" : "0";
}

function many(value: number) {
  return value >= 1e6 ? `${(value / 1e6).toFixed(1).replace(/\.0$/, "")} million` : Math.round(value).toLocaleString("en-US");
}

function time(seconds: number) {
  // A little below a unit already is that unit, nobody reads 60 minutes
  const [size, unit] = seconds >= 3570 ? [3600, "hour"] : seconds >= 59.5 ? [60, "minute"] : [1, "second"];
  const shown = amount(seconds / size);

  return `${shown} ${unit}${shown === "1" ? "" : "s"}`;
}

export type Fact = { what: string; dollars: number; free?: boolean; used: string; price: string };

function code(used: Code): Fact[] {
  return [
    { what: "Running your code", dollars: used.cpuDollars, used: time(used.cpuSeconds), price: "$0.072 an hour" },
    { what: "Memory", dollars: used.memoryDollars, used: `${amount(used.megabyteMinutes / 60)} MB for an hour`, price: "$0.003 each" },
  ];
}

function ticks(used: Ticks): Fact[] {
  return [{ what: "Ticks", dollars: used.countDollars, used: many(used.ticks), price: "$0.05 a million" }, ...code(used)];
}

// What a service cost is made of, in words people know
export function factsOf(used: Services, service: ServiceId): Fact[] {
  if (service === "plugins" && used.plugins) {
    const { runs, paidRuns, countDollars } = used.plugins;
    const paid = paidRuns >= 1;

    return [{ what: "Runs", dollars: countDollars, free: !paid, used: many(runs), price: paid ? `${many(paidRuns)} above your plan, $0.20 a million` : "in your plan" }, ...code(used.plugins)];
  }

  if (service === "realtime" && used.realtime) {
    return [
      { what: "Sent to players", dollars: used.realtime.readDollars, used: bytes(used.realtime.readBytes), price: "$0.10 a GB" },
      { what: "Written", dollars: used.realtime.writeDollars, used: bytes(used.realtime.writeBytes), price: "$0.20 a GB" },
    ];
  }

  if (service === "files" && used.files) {
    return [{ what: "Downloaded by players", dollars: used.files.dollars, used: bytes(used.files.downloadBytes), price: "$0.08 a GB" }];
  }

  if (service === "mails" && used.mails) {
    return [{ what: "Sent from an Ansekai address", dollars: used.mails.dollars, used: many(used.mails.count), price: "$0.20 a thousand" }];
  }

  const loops = service === "rooms" || service === "loops" || service === "mixed" ? used[service] : undefined;

  return loops ? ticks(loops) : [];
}
