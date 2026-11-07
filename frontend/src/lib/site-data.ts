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

export const headlineStats = [
  { value: "2.4M", label: "Players online right now" },
  { value: "38M", label: "Matches played today" },
  { value: "412", label: "Games live on Anteiku" },
  { value: "99.98%", label: "Uptime over 90 days" },
];

export const sampleGames = [
  { name: "Ashen Pact", genre: "Action RPG" },
  { name: "Neon Drift 9", genre: "Racing" },
  { name: "Hollow Keep", genre: "Survival" },
  { name: "Orbit Tactics", genre: "Strategy" },
  { name: "Tiny Harbor", genre: "Sandbox" },
  { name: "Last Lantern", genre: "Co-op horror" },
  { name: "Duel Atelier", genre: "Card game" },
  { name: "Iron Pigeons", genre: "Fighting" },
  { name: "Mossfall", genre: "Adventure" },
  { name: "Dropzone Sigma", genre: "Battle royale" },
];

export const genres = [
  { name: "Battle royale", players: "100", tick: "30 Hz", tone: "#ffe0d2" },
  { name: "Fighting", players: "2", tick: "60 Hz", tone: "#e4dff7" },
  { name: "Racing", players: "12", tick: "60 Hz", tone: "#d5e9f6" },
  { name: "MMO", players: "5,000", tick: "10 Hz", tone: "#dbf3e0" },
  { name: "Card game", players: "2 to 8", tick: "Turn based", tone: "#fbeccb" },
  { name: "Sandbox", players: "64", tick: "20 Hz", tone: "#d6f1ee" },
  { name: "Tactics", players: "4", tick: "Turn based", tone: "#f6dfe9" },
  { name: "Co-op horror", players: "4", tick: "30 Hz", tone: "#e3e3ee" },
];

export const liveEvents = [
  { game: "Ashen Pact", text: "Season 4 went live in all regions" },
  { game: "Dropzone Sigma", text: "Squad NIGHTSHIFT won lobby 8841" },
  { game: "Neon Drift 9", text: "New lap record on Kyoto Loop, 1:12.408" },
  { game: "Hollow Keep", text: "Wipe scheduled for Friday 18:00" },
  { game: "Duel Atelier", text: "Weekend cup filled all 2,048 seats" },
  { game: "Mossfall", text: "Guild Lanternfish reached level 40" },
  { game: "Tiny Harbor", text: "1,000,000th island saved" },
  { game: "Orbit Tactics", text: "Ranked season ended, rewards sent" },
  { game: "Iron Pigeons", text: "Rollback patch shipped without downtime" },
  { game: "Last Lantern", text: "Double XP weekend started" },
];

export const leaderboard = [
  { name: "MOONWORM", game: "Ashen Pact", score: "48,920" },
  { name: "KAYRA", game: "Neon Drift 9", score: "47,315" },
  { name: "pixel_nun", game: "Dropzone Sigma", score: "46,002" },
  { name: "Tofu Bandit", game: "Duel Atelier", score: "44,871" },
  { name: "grimlock99", game: "Iron Pigeons", score: "43,560" },
  { name: "SEREN", game: "Orbit Tactics", score: "42,118" },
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

export const stories = [
  { quote: "We moved three games over in a month and shut down the servers nobody wanted to touch.", name: "Mira Sol", role: "Technical director", studio: "Blackwell Forge" },
  { quote: "Launch night went to six times the forecast. We spent it reading reviews instead of restarting boxes.", name: "Jonas Eide", role: "Lead engineer", studio: "Paper Comet" },
  { quote: "Our designers run events from the panel now, so a season no longer waits for a patch.", name: "Aylin Demir", role: "Live ops lead", studio: "Tiny Harbor Co" },
];

export const planFeatures = [
  { name: "Games", values: ["1", "5", "Unlimited"] },
  { name: "Monthly players", values: ["1,000", "50,000", "500,000"] },
  { name: "Regions", values: ["1", "3", "All"] },
  { name: "Matchmaking", values: [true, true, true] },
  { name: "Cloud saves", values: ["100 MB", "1 GB", "10 GB"] },
  { name: "Live ops calendar", values: [false, true, true] },
  { name: "Team roles", values: [false, true, true] },
  { name: "Audit log", values: [false, false, true] },
  { name: "Support", values: ["Community", "Email", "Priority"] },
];

export const questions = [
  { question: "Which engines can I use?", answer: "Anything that can open a socket. Unity, Unreal, Godot and custom engines all talk to the same API." },
  { question: "Can I run my own game server code?", answer: "Yes. Upload a Linux build and Anteiku starts it when a match is ready, then shuts it down when the round ends." },
  { question: "Do I need one account per game?", answer: "No. One studio account holds every game, and each person gets a role for each game." },
  { question: "What happens when I pass my player limit?", answer: "Players keep getting in. You get an email and can move to a bigger plan before the next billing date." },
  { question: "Can I export my data?", answer: "Accounts, saves and economy history can be exported as JSON at any time." },
  { question: "How do regions work?", answer: "Pick the regions for each game. Players land on the closest one that has room." },
];
