// Everything here is made up for the landing page, none of it comes from a real game or studio

export const tickerEvents = [
  "VEX_07 joined EU-CENTRAL",
  "Guild ASHEN PACT cleared RAID 4",
  "Match found in 1.2s",
  "MOONWORM reached DIAMOND II",
  "HOLLOW KEEP patch 2.4 went live",
  "Cloud save synced for 12,803 players",
  "NEON DRIFT 9 season 3 started",
  "Cheater banned on AP-TOKYO",
  "New high score: 9,981,200",
  "Party of 5 queued for RANKED",
];

export type Genre = {
  id: string;
  name: string;
  tagline: string;
  tickRate: number;
  matchSize: string;
  stats: { label: string; value: number }[];
  loadout: string[];
};

export const genres: Genre[] = [
  {
    id: "fps",
    name: "SHOOTER",
    tagline: "Every millisecond is a headshot or a miss.",
    tickRate: 128,
    matchSize: "5v5",
    stats: [
      { label: "Latency need", value: 96 },
      { label: "Match rate", value: 72 },
      { label: "Anti-cheat", value: 100 },
      { label: "Persistence", value: 30 },
    ],
    loadout: ["Matchmaker", "Anti-Cheat", "Replays"],
  },
  {
    id: "mmo",
    name: "MMORPG",
    tagline: "A world that stays on when your players log off.",
    tickRate: 20,
    matchSize: "4,000 per realm",
    stats: [
      { label: "Latency need", value: 48 },
      { label: "Match rate", value: 22 },
      { label: "Anti-cheat", value: 66 },
      { label: "Persistence", value: 100 },
    ],
    loadout: ["Cloud Saves", "Economy", "Guilds"],
  },
  {
    id: "br",
    name: "BATTLE ROYALE",
    tagline: "A hundred players, one safe zone and a very busy server.",
    tickRate: 60,
    matchSize: "100 FFA",
    stats: [
      { label: "Latency need", value: 84 },
      { label: "Match rate", value: 92 },
      { label: "Anti-cheat", value: 90 },
      { label: "Persistence", value: 40 },
    ],
    loadout: ["Matchmaker", "Live Ops", "Telemetry"],
  },
  {
    id: "racing",
    name: "RACING",
    tagline: "Ghost laps, photo finishes and nobody rubberbanding.",
    tickRate: 90,
    matchSize: "12 cars",
    stats: [
      { label: "Latency need", value: 88 },
      { label: "Match rate", value: 64 },
      { label: "Anti-cheat", value: 58 },
      { label: "Persistence", value: 52 },
    ],
    loadout: ["Leaderboards", "Replays", "Cloud Saves"],
  },
  {
    id: "rogue",
    name: "ROGUELIKE",
    tagline: "Runs end. Unlocks, seeds and bragging rights don't.",
    tickRate: 30,
    matchSize: "1-4 co-op",
    stats: [
      { label: "Latency need", value: 34 },
      { label: "Match rate", value: 28 },
      { label: "Anti-cheat", value: 24 },
      { label: "Persistence", value: 88 },
    ],
    loadout: ["Cloud Saves", "Daily Seeds", "Leaderboards"],
  },
  {
    id: "card",
    name: "CARD BATTLER",
    tagline: "Turn based, but the economy never sleeps.",
    tickRate: 10,
    matchSize: "1v1",
    stats: [
      { label: "Latency need", value: 18 },
      { label: "Match rate", value: 80 },
      { label: "Anti-cheat", value: 76 },
      { label: "Persistence", value: 94 },
    ],
    loadout: ["Economy", "Matchmaker", "Live Ops"],
  },
];

export type Item = {
  name: string;
  rarity: "Common" | "Rare" | "Epic" | "Legendary";
  icon: string;
  effect: string;
  lore: string;
};

export const items: Item[] = [
  { name: "Matchmaker", rarity: "Legendary", icon: "⚔", effect: "+40% fair matches", lore: "Pairs rivals by skill, ping and party size." },
  { name: "Anti-Cheat Ward", rarity: "Epic", icon: "◈", effect: "-92% aimbots", lore: "The server is the referee, clients only ask." },
  { name: "Cloud Saves", rarity: "Rare", icon: "▣", effect: "Never lose a run", lore: "Progress follows players across devices." },
  { name: "Leaderboards", rarity: "Rare", icon: "♛", effect: "+1 rivalry", lore: "Global, friends and seasonal tables." },
  { name: "Economy Ledger", rarity: "Epic", icon: "◎", effect: "No duped gold", lore: "Every coin and item has a receipt." },
  { name: "Party System", rarity: "Common", icon: "❖", effect: "+3 friends", lore: "Invites, lobbies and voice ready groups." },
  { name: "Live Ops Scroll", rarity: "Epic", icon: "✦", effect: "Events without patches", lore: "Change the game from the panel." },
  { name: "Telemetry Lens", rarity: "Common", icon: "◐", effect: "See every drop-off", lore: "Know where players quit." },
];

export const bossMoves = [
  { name: "TRAFFIC SPIKE", text: "Launch day sent 1,840,000 requests per second." },
  { name: "PACKET STORM", text: "Launch day threw 4,000,000 UDP packets per second." },
  { name: "QUEUE SLAM", text: "Launch day filled the accept queue." },
  { name: "SLOW LORIS", text: "Launch day sent a client that never reads." },
];

export const playerMoves = [
  { name: "IO_URING STRIKE", damage: 24 },
  { name: "ZERO COPY SLASH", damage: 18 },
  { name: "HUGE PAGE GUARD", damage: 14 },
  { name: "MULTISHOT VOLLEY", damage: 22 },
];

export const regions = [
  { id: "eu", name: "FRANKFURT", code: "EU-C", ping: 11, players: "48,120", x: 500, y: 120 },
  { id: "us", name: "VIRGINIA", code: "US-E", ping: 18, players: "62,904", x: 250, y: 170 },
  { id: "br", name: "SAO PAULO", code: "SA-E", ping: 34, players: "12,377", x: 320, y: 330 },
  { id: "sg", name: "SINGAPORE", code: "AP-SE", ping: 27, players: "21,650", x: 760, y: 280 },
  { id: "jp", name: "TOKYO", code: "AP-NE", ping: 14, players: "33,018", x: 880, y: 150 },
  { id: "au", name: "SYDNEY", code: "AP-S", ping: 41, players: "6,323", x: 900, y: 350 },
];

export const leaderboard = [
  { rank: 1, game: "ASHEN PACT", studio: "Blackwell Forge", genre: "MMORPG", players: "184,392", uptime: "99.99%" },
  { rank: 2, game: "NEON DRIFT 9", studio: "Sidewalk Arcade", genre: "Racing", players: "96,210", uptime: "99.98%" },
  { rank: 3, game: "HOLLOW KEEP", studio: "Lantern Moth", genre: "Roguelike", players: "71,884", uptime: "99.97%" },
  { rank: 4, game: "LAST SIGNAL", studio: "Static Bloom", genre: "Battle Royale", players: "58,002", uptime: "99.95%" },
  { rank: 5, game: "TINY GOBLIN INC", studio: "Mudfoot Games", genre: "Management", players: "32,761", uptime: "99.99%" },
  { rank: 6, game: "ORBIT TACTICS", studio: "Halfmoon Works", genre: "Strategy", players: "19,430", uptime: "99.94%" },
];

export const quests = [
  { title: "Create your account", detail: "Sign up with email or Google.", xp: 100, done: true },
  { title: "Register your first game", detail: "Give it a name and a home in the panel.", xp: 250, done: false },
  { title: "Drop in the SDK", detail: "A few lines in your engine of choice.", xp: 500, done: false },
  { title: "Open your first server", detail: "Pick a region and press start.", xp: 750, done: false },
  { title: "Survive launch day", detail: "Watch the boss fall from the panel.", xp: 5000, done: false },
];

export const cheatCodes = [
  {
    id: "csharp",
    label: "C#",
    code: `var match = await Anteiku.Matchmaking.Join(new Ticket {
    Mode = "ranked",
    Region = Region.Nearest,
    Party = party.Members,
});

await match.Connect();`,
  },
  {
    id: "cpp",
    label: "C++",
    code: `auto match = co_await anteiku::matchmaking().join({
    .mode = "ranked",
    .region = anteiku::Region::Nearest,
    .party = party.members(),
});

co_await match.connect();`,
  },
  {
    id: "gd",
    label: "GDScript",
    code: `var match = await Anteiku.matchmaking.join({
    "mode": "ranked",
    "region": Anteiku.NEAREST,
    "party": party.members,
})

await match.connect()`,
  },
];

export const difficulties = [
  { name: "EASY", title: "Solo Dev", price: "$0", note: "forever", perks: ["1 game", "1,000 players a month", "Community support"], featured: false },
  { name: "NORMAL", title: "Indie Studio", price: "$49", note: "a month", perks: ["5 games", "50,000 players a month", "Leaderboards and saves"], featured: true },
  { name: "HARD", title: "Live Team", price: "$299", note: "a month", perks: ["Unlimited games", "500,000 players a month", "Live ops and economy"], featured: false },
  { name: "NIGHTMARE", title: "Launch Day", price: "Call us", note: "and bring coffee", perks: ["Dedicated servers", "No player limit", "A human on call"], featured: false },
];

export const patchNotes = [
  { version: "0.3.0", title: "The Title Screen Update", notes: ["New landing page you can actually play", "Panel accounts with Google sign in"] },
  { version: "0.2.0", title: "Hello, Server", notes: ["First HTTP routes on the Kagune engine", "PostgreSQL joined the party"] },
  { version: "0.1.0", title: "Press Start", notes: ["Project created", "Nothing worked, everyone was happy"] },
];

export const npcQuotes = [
  { name: "OLD SYSADMIN", role: "Keeper of the Server Room", face: "◉_◉", text: "It's dangerous to launch alone. Take this backend." },
  { name: "THE MERCHANT", role: "Sells Battle Passes", face: "$_$", text: "Stranger! Every transaction in the ledger, not a single coin duped. Heh heh." },
  { name: "QA GOBLIN", role: "Finder of Terrible Bugs", face: ">_<", text: "I jumped into the corner four hundred times. The server stayed up. I am so disappointed." },
];
