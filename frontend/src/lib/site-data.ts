// Pictures and chart data of the landing page, its words live in landing.ts

export const crew = [
  { image: "/characters/action.webp", width: 703, height: 900, title: "Action", text: "Lobbies, invites and quick rounds with friends.", tone: "#ffe0d2" },
  { image: "/characters/adventure.webp", width: 713, height: 900, title: "Adventure", text: "Saves and worlds that are still there tomorrow.", tone: "#d5e9f6" },
  { image: "/characters/rpg.webp", width: 724, height: 900, title: "RPG", text: "Guilds, inventories and progress on every account.", tone: "#e4dff7" },
  { image: "/characters/survival.webp", width: 710, height: 900, title: "Survival", text: "Shared bases, loot and wipes on your schedule.", tone: "#dbf3e0" },
] as const;

export const panelGames = [
  { name: "Ashen Pact", players: "184,392" },
  { name: "Neon Drift 9", players: "96,210" },
  { name: "Hollow Keep", players: "71,884" },
  { name: "Orbit Tactics", players: "1,204" },
];

export const panelChart = [38, 42, 40, 47, 55, 52, 61, 68, 64, 73, 79, 76, 84, 92, 88, 95, 100, 94, 86, 90, 82, 74, 70, 66];

export type PlanId = "solo" | "studio" | "live";

export const plans: { id: PlanId; name: string; action: string; featured?: boolean; price: string; note: string; perks: string[] }[] = [
  { id: "solo", name: "Solo", action: "Start for free", price: "$0", note: "For your first game", perks: ["1 game", "1 GB cloud saves", "1 MB cache in memory", "1 loop at 5 ticks a second", "1 million plugin runs a month", "Files up to 50 MB", "Every module, any region"] },
  { id: "studio", name: "Studio", action: "Choose Studio", featured: true, price: "$49", note: "per month", perks: ["5 games", "50 GB cloud saves", "32 MB cache in memory", "5 loops at 20 ticks a second", "10 million plugin runs a month", "Files up to 1 GB", "Every module, any region"] },
  { id: "live", name: "Live", action: "Go Live", price: "$299", note: "per month", perks: ["Unlimited games", "500 GB cloud saves", "256 MB cache in memory", "20 loops at 60 ticks a second", "100 million plugin runs a month", "Files up to 5 GB", "Every module, any region"] },
];

// What each plan gives in numbers, the payment page shows them before and after like stats after a level up
export const planStats: Record<PlanId, { label: string; value: string }[]> = {
  solo: [
    { label: "Games", value: "1" },
    { label: "Cloud saves", value: "1 GB" },
    { label: "Cache in memory", value: "1 MB" },
    { label: "Loops", value: "1 at 5/s" },
    { label: "Plugin runs a month", value: "1M" },
  ],
  studio: [
    { label: "Games", value: "5" },
    { label: "Cloud saves", value: "50 GB" },
    { label: "Cache in memory", value: "32 MB" },
    { label: "Loops", value: "5 at 20/s" },
    { label: "Plugin runs a month", value: "10M" },
  ],
  live: [
    { label: "Games", value: "No limit" },
    { label: "Cloud saves", value: "500 GB" },
    { label: "Cache in memory", value: "256 MB" },
    { label: "Loops", value: "20 at 60/s" },
    { label: "Plugin runs a month", value: "100M" },
  ],
};

// Thousands of players, one reading every half hour from 18:00
export const launchNight = [3, 4, 6, 9, 14, 62, 148, 236, 301, 352, 389, 412, 404, 391, 366, 331, 289, 244, 203, 171, 146, 128, 117, 109, 104];

export const networkRegions = [
  { name: "Frankfurt", ping: 11, players: "812K" },
  { name: "Tokyo", ping: 14, players: "544K" },
  { name: "Virginia", ping: 18, players: "631K" },
  { name: "Singapore", ping: 27, players: "263K" },
  { name: "Sao Paulo", ping: 34, players: "150K" },
];

export const degradedDay = 61;

export const codeSamples = [
  {
    label: "C#",
    code: `var ticket = await Anteiku.Matchmaking.Join(new Queue {
    Name = "ranked",
    Party = party.Members,
});

var room = await ticket.Ready();
Network.Connect(room.Address, room.Token);`,
  },
  {
    label: "C++",
    code: `auto ticket = anteiku::matchmaking::join({
    .name = "ranked",
    .party = party.members(),
});

ticket.on_ready([](const anteiku::Room& room) {
    network.connect(room.address, room.token);
});`,
  },
  {
    label: "TypeScript",
    code: `const ticket = await anteiku.matchmaking.join({
  name: "ranked",
  party: party.members,
});

const room = await ticket.ready();
network.connect(room.address, room.token);`,
  },
];
