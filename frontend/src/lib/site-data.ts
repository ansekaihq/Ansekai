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
  { id: "solo", name: "Solo", action: "Start for free", price: "$0", note: "For your first game", perks: ["1 game", "1 GB cloud saves", "1 MB cache in memory", "1 loop at 5 ticks a second", "1 million plugin runs a month", "$2 of use included a month", "Files up to 50 MB", "Every module, any region"] },
  { id: "studio", name: "Studio", action: "Choose Studio", featured: true, price: "$49", note: "per month", perks: ["5 games", "50 GB cloud saves", "32 MB cache in memory", "5 loops at 20 ticks a second", "10 million plugin runs a month", "$20 of use included a month", "Files up to 1 GB", "Every module, any region"] },
  { id: "live", name: "Live", action: "Go Live", price: "$299", note: "per month", perks: ["Unlimited games", "500 GB cloud saves", "256 MB cache in memory", "20 loops at 60 ticks a second", "100 million plugin runs a month", "$75 of use included a month", "Files up to 5 GB", "Every module, any region"] },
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
