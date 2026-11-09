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
  { id: "solo", name: "Solo", action: "Start for free", price: "$0", note: "For your first game", perks: ["1 game", "1,000 monthly players", "1 region", "Matchmaking", "100 MB cloud saves", "Community support"] },
  { id: "studio", name: "Studio", action: "Choose Studio", featured: true, price: "$49", note: "per month", perks: ["5 games", "50,000 monthly players", "3 regions", "Matchmaking", "1 GB cloud saves", "Live ops calendar", "Team roles", "Email support"] },
  { id: "live", name: "Live", action: "Go Live", price: "$299", note: "per month", perks: ["Unlimited games", "500,000 monthly players", "All regions", "Matchmaking", "10 GB cloud saves", "Live ops calendar", "Team roles", "Audit log", "Priority support"] },
];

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

// The backend accepts the same list
export const gameGenres = ["Action", "Adventure", "Battle royale", "Card game", "Fighting", "MMO", "Racing", "RPG", "Sandbox", "Strategy", "Survival", "Other"];
