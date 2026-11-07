// Sample figures for the landing page, only the Kagune numbers are measured

export const crew = [
  { image: "/characters/barbarian.webp", width: 386, height: 710, title: "Action", text: "Lobbies, invites and quick rounds with friends.", tone: "#ffe0d2" },
  { image: "/characters/knight.webp", width: 454, height: 708, title: "Adventure", text: "Saves and worlds that are still there tomorrow.", tone: "#d5e9f6" },
  { image: "/characters/mage.webp", width: 626, height: 808, title: "RPG", text: "Guilds, inventories and progress on every account.", tone: "#e4dff7" },
  { image: "/characters/rogue.webp", width: 488, height: 631, title: "Survival", text: "Shared bases, loot and wipes on your schedule.", tone: "#dbf3e0" },
] as const;

export const panelGames = [
  { name: "Ashen Pact", players: "184,392" },
  { name: "Neon Drift 9", players: "96,210" },
  { name: "Hollow Keep", players: "71,884" },
  { name: "Orbit Tactics", players: "1,204" },
];

export const panelChart = [38, 42, 40, 47, 55, 52, 61, 68, 64, 73, 79, 76, 84, 92, 88, 95, 100, 94, 86, 90, 82, 74, 70, 66];

export const regions = [
  { name: "Frankfurt", ping: "11 ms", x: 50, y: 34 },
  { name: "Virginia", ping: "18 ms", x: 27, y: 42 },
  { name: "Tokyo", ping: "14 ms", x: 84, y: 40 },
  { name: "Singapore", ping: "27 ms", x: 74, y: 62 },
  { name: "Sao Paulo", ping: "34 ms", x: 34, y: 72 },
];

export const seasonTiers = ["Daily quests", "Limited skins", "Double XP weekend", "Guild war", "Season finale"];

export const plans = [
  { name: "Solo", action: "Start for free", price: "$0", note: "For your first game", perks: ["1 game", "1,000 monthly players", "Community support"] },
  { name: "Studio", action: "Choose Studio", featured: true, price: "$49", note: "per month", perks: ["5 games", "50,000 monthly players", "Team roles"] },
  { name: "Live", action: "Go Live", price: "$299", note: "per month", perks: ["Unlimited games", "500,000 monthly players", "Priority support"] },
];
