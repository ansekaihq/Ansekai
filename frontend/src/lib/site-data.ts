import type { Language } from "@/lib/i18n";

// Pictures and chart data of the landing page, its words live in landing.ts

// What Ansekai is in two sentences, for search results and shared links. The share image prints only the first one, so it stands alone
export const siteDescription = "Open source backend for multiplayer games, hosted or on your own server. Matchmaking, server rooms, player accounts, cloud saves, realtime data and files.";

export type Picture = "dragon" | "robot" | "mage" | "engineer" | "inkpop";

// What each picture shows, for people who don't see it and for search engines. It belongs to the picture and not to the words of the admin
export const pictureAlt: Record<Language, Record<Picture, string>> = {
  en: {
    dragon: "A child in a green dragon costume, jumping",
    robot: "A small round robot with one green eye and a backpack",
    mage: "A young mage with purple hair, a patched hat and a glowing staff",
    engineer: "A girl with teal hair and goggles, sitting on a crate and playing a handheld console",
    inkpop: "The mascot of Inkpop, a smiling purple drop of ink with a yellow pencil",
  },
  tr: {
    dragon: "Yeşil ejderha kostümüyle zıplayan bir çocuk",
    robot: "Tek gözü yeşil, sırt çantalı küçük yuvarlak bir robot",
    mage: "Mor saçlı, yamalı şapkalı ve ışıldayan asalı genç bir büyücü",
    engineer: "Sandığın üstünde oturup el konsoluyla oynayan, gözlüklü ve yeşil saçlı bir kız",
    inkpop: "Inkpop'un maskotu, sarı kalemli, gülümseyen mor bir mürekkep damlası",
  },
};

export const crew = [
  { picture: "dragon", image: "/characters/dragon.webp", width: 720, height: 900, tone: "#ffe0d2" },
  { picture: "robot", image: "/characters/robot.webp", width: 720, height: 900, tone: "#d5e9f6" },
  { picture: "mage", image: "/characters/mage.webp", width: 720, height: 900, tone: "#e4dff7" },
  { picture: "engineer", image: "/characters/engineer.webp", width: 720, height: 900, tone: "#dbf3e0" },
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
  { id: "solo", name: "Solo", action: "Start for free", price: "$0", note: "For your first game", perks: ["1 game", "1 GB cloud saves", "1 MB cache in memory", "1 loop at 5 ticks a second", "1 million plugin runs a month", "$2 of use included a month", "Files up to 50 MB", "Mails from 1 address of your own", "Every module, any region"] },
  { id: "studio", name: "Studio", action: "Choose Studio", featured: true, price: "$49", note: "per month", perks: ["5 games", "50 GB cloud saves", "32 MB cache in memory", "5 loops at 20 ticks a second", "10 million plugin runs a month", "$20 of use included a month", "Files up to 1 GB", "Mails from 5 addresses a game", "Every module, any region"] },
  { id: "live", name: "Live", action: "Go Live", price: "$299", note: "per month", perks: ["Unlimited games", "500 GB cloud saves", "256 MB cache in memory", "20 loops at 60 ticks a second", "100 million plugin runs a month", "$75 of use included a month", "Files up to 5 GB", "Mails from 100 addresses a game", "Every module, any region"] },
];

// What each plan gives in numbers, the payment page shows them before and after like stats after a level up
export const planStats: Record<PlanId, { label: string; value: string }[]> = {
  solo: [
    { label: "Games", value: "1" },
    { label: "Cloud saves", value: "1 GB" },
    { label: "Cache in memory", value: "1 MB" },
    { label: "Loops", value: "1 at 5/s" },
    { label: "Plugin runs a month", value: "1M" },
    { label: "Use included a month", value: "$2" },
  ],
  studio: [
    { label: "Games", value: "5" },
    { label: "Cloud saves", value: "50 GB" },
    { label: "Cache in memory", value: "32 MB" },
    { label: "Loops", value: "5 at 20/s" },
    { label: "Plugin runs a month", value: "10M" },
    { label: "Use included a month", value: "$20" },
  ],
  live: [
    { label: "Games", value: "No limit" },
    { label: "Cloud saves", value: "500 GB" },
    { label: "Cache in memory", value: "256 MB" },
    { label: "Loops", value: "20 at 60/s" },
    { label: "Plugin runs a month", value: "100M" },
    { label: "Use included a month", value: "$75" },
  ],
};

// Thousands of players, one reading every half hour from 18:00
export const launchNight = [3, 4, 6, 9, 14, 62, 148, 236, 301, 352, 389, 412, 404, 391, 366, 331, 289, 244, 203, 171, 146, 128, 117, 109, 104];


// Real code of the Web SDK and of a room, the landing shows what a game really writes
export const codeSamples = [
  {
    label: "TypeScript",
    code: `import { createClient } from "@ansekai/web";

const ansekai = createClient({ url, gameKey });
await ansekai.auth.login(email, password);

// Wait in the closest region until a room opens
const info = await ansekai.rooms.match("duel");
const room = await ansekai.rooms.join(info.id);

room.on("state", () => draw(room.state));

function frame() {
  room.input({
    move: stick(),
    aim: aim(),
    fire: trigger(),
    at: room.renderTime(),
  });
  requestAnimationFrame(frame);
}`,
  },
  {
    label: "Luau",
    code: `-- The room runs on the server, next to its players
ansekai.on("join", function(ctx, player)
  ansekai.room.state.set("players/" .. player, {
    hp = 100,
    at = vector.create(0, 0, 0),
  })
end)

ansekai.on("message", function(ctx, player, input)
  local me = ansekai.room.state.get("players/" .. player)
  local aim = input.aim

  if input.fire then
    -- The moment the player saw, not now
    local hit = ansekai.history.raycast(input.at, me.at,
      vector.create(aim.x, aim.y, aim.z), 200, { player = player })

    if hit and hit.part == "head" then
      ansekai.room.broadcast({ headshot = hit.id, by = player })
    end
  end
end)`,
  },
];
