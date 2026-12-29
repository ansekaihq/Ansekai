// What a game jam gives the one game somebody makes for it, 0 means like the plan. The game gets the higher one of the two
export type JamLimits = {
  loops: number; // Loops that run at once in one game
  loopTicks: number; // Ticks in a second of a loop
  roomTicks: number; // Ticks in a second of a room
  rooms: number; // Rooms of one game open at once
};

// The place a jam gives for one game, beside those of the plan. The limits are what a game has there: the higher ones of the plan and the jam
export type JamPlace = { slug: string; name: string; scene: string; logo: string | null; endsAt: string; limits: JamLimits };

// The game in such a place, null while it is free
type Held = { game: { id: string; name: string } | null };

// What an account in game jams has beside its plan
export type CustomPlan = {
  jams: (JamPlace & Held)[];
  endsAt: string; // The first of them
  plan: JamLimits; // What every other game has
};

// What the settings of a game pick from
export type GameJams = {
  jam: string | null; // The one it is for
  jams: (JamPlace & Held)[]; // Those the account is in
  planLimits: JamLimits; // Without a jam
  planFull: boolean; // The plan has no room for one more game
};

export type JamState = "open" | "full" | "closed" | "over";

// What anyone sees of a jam who has its link
export type PublicJam = {
  slug: string;
  name: string;
  page: string; // The page of the jam, may be empty
  about: string; // A sentence or two of the admin about it, may be empty
  scene: string; // The picture behind it, see lib/jam-scenes. Empty when the admin picked none
  logo: string | null; // The address of its logo
  itch: boolean; // Its page is on itch.io
  limits: JamLimits;
  free: JamLimits; // What Solo gives
  endsAt: string;
  state: JamState;
  shown?: boolean; // The landing names it, search engines may find its page
  members: number; // How many joined through this server, only the page of the jam has it
};

export type ShownJams = { jams: Omit<PublicJam, "free" | "shown" | "members">[]; free: JamLimits };

export type Jam = Omit<PublicJam, "free" | "shown" | "members"> & { joined: { at: string; game: { id: string; name: string; locked: boolean } | null } | null };

export type Jams = {
  jams: Jam[];
  plan: JamLimits; // What the plan gives without a jam
  gameLimit: number | null; // Of the plan alone, null means no limit: a jam gives no more games then
};

export type AdminJam = {
  id: string;
  slug: string;
  name: string;
  page: string;
  about: string;
  scene: string;
  logo: string | null;
  shown: boolean; // On the landing
  itch: boolean;
  limits: JamLimits;
  seats: number;
  members: number; // Who holds a place
  code: string;
  link: string; // The whole address with the code, for the page of the jam
  open: boolean;
  endsAt: string;
  over: boolean;
  createdAt: string;
};

export type AdminJams = { jams: AdminJam[]; free: JamLimits };

export type JamMember = {
  userId: string;
  email: string;
  name: string;
  game: string | null; // The name of the game in the place of the jam
  joinedAt: string;
  removedAt: string | null;
};

// What the admin gave the people of a jam: a plan for some months, or balance
export type JamGift = {
  id: string;
  plan: string | null; // Null for balance
  months: number;
  cents: number;
  audience: "all" | "game" | "one"; // Everybody, those with a game in the jam, or one person
  person: { userId: string; name: string; email: string } | null;
  atEnd: boolean; // It waits for the end of the jam
  createdAt: string;
  begunAt: string | null; // From here on it can't be cancelled
  doneAt: string | null;
  cancelledAt: string | null;
  given: number;
  skipped: number; // They have the plan or a better one, or are banned
  failed: number;
};

export type AdminJamGifts = { gifts: JamGift[]; balance: boolean }; // Balance can only be given while payments are on

// How the short name of a jam and its code look, both come in with an address anybody could have written
export const slugShape = "[a-z0-9][a-z0-9-]{0,38}[a-z0-9]";
export const codeShape = "[A-Za-z0-9-]{4,40}";

const slugOnly = new RegExp(`^${slugShape}$`);
const codeOnly = new RegExp(`^${codeShape}$`);

export function isSlug(value: unknown): value is string {
  return typeof value === "string" && slugOnly.test(value);
}

export function isJamCode(value: unknown): value is string {
  return typeof value === "string" && codeOnly.test(value);
}

// Somebody may type a code in groups with spaces, an address keeps it in one piece
export function plainCode(code: string) {
  return code.replace(/\s/g, "");
}

// The public page of a jam, and its place on the screen of a signed in account. Both carry the code of a link along
export function jamPage(slug: string, code = "") {
  return `/jam/${slug}${code && `?code=${code}`}`;
}

export function jamScreen(slug: string, code = "") {
  return `/dashboard/jams?jam=${slug}${code && `&code=${code}`}`;
}

// The limits in the order a page tells them
const limitWords: { key: keyof JamLimits; short: string; about: string }[] = [
  { key: "roomTicks", short: "ticks a second in rooms", about: "That is how often the server updates a match." },
  { key: "loops", short: "loops at once", about: "A loop is your own code that keeps running on the server." },
  { key: "rooms", short: "rooms open at once", about: "A room is one match on the server." },
  { key: "loopTicks", short: "ticks a second in loops", about: "That is how often your code runs." },
];

export type Gain = { key: keyof JamLimits; value: number; had: number; short: string; about: string };

// Only what a jam gives above a plan, the rest changes nothing for its game
export function gains(limits: JamLimits, plan: JamLimits): Gain[] {
  return limitWords.filter(({ key }) => limits[key] > plan[key]).map((words) => ({ ...words, value: limits[words.key], had: plan[words.key] }));
}

// What a game has in a place, in one line
export function placeText({ roomTicks, loops }: JamLimits) {
  return `Rooms at ${roomTicks} ticks a second, ${loops} ${loops === 1 ? "loop" : "loops"}`;
}

// The jams of an account in one line
export function jamNames(jams: { name: string }[]) {
  return new Intl.ListFormat("en").format(jams.map(({ name }) => name));
}

// The day alone, where the hour would only be in the way
export function dayText(iso: string) {
  return new Date(iso).toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric", timeZone: "UTC" });
}

// A jam ends at one moment for everybody, so the hour stands there with its zone: 14 March 2027, 22:00 UTC
export function endText(iso: string) {
  return `${dayText(iso)}, ${new Date(iso).toISOString().slice(11, 16)} UTC`;
}
