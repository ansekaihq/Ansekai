// Sample figures for the landing page, only the Kagune numbers are measured

export const crew = [
  { hero: "bean", title: "Party games", text: "Lobbies, invites and quick rounds for friends.", tone: "#ffe3d8" },
  { hero: "slime", title: "RPGs", text: "Saves, inventories and worlds that stay online.", tone: "#d7f1fc" },
  { hero: "robot", title: "Sci-fi shooters", text: "Fast sessions with the server as referee.", tone: "#e6e0ff" },
  { hero: "blocky", title: "Sandbox", text: "Big persistent builds shared by many players.", tone: "#dcf3e1" },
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
  { name: "Solo", price: "$0", note: "For your first game", perks: ["1 game", "1,000 monthly players", "Community support"] },
  { name: "Studio", price: "$49", note: "per month", perks: ["5 games", "50,000 monthly players", "Team roles"] },
  { name: "Live", price: "$299", note: "per month", perks: ["Unlimited games", "500,000 monthly players", "Priority support"] },
];
