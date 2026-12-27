// Every page has a place of its own: a wide picture under its headline, closer ones for its parts, and colors taken from them. No picture stands on two pages,
// only the cards that lead to another page show the place it has. How the files are named and where they come from: public/worlds/CREDITS.md
export type View = { file: string; alt: string };

export type World = {
  scene: string; // public/worlds/<scene>.webp, with -small for narrow windows and -phone for tall ones
  alt: string;
  words: string; // The headline in the sky
  accent: string; // White text stands on it, and it is text on white
  soft: string;
  choices?: { ours: View; theirs: View[] }; // What lies behind the doors of a comparison, in the order of the page
  flags?: boolean; // Ansekai is what lies on the left of the picture and the other one what lies on the right
  view?: View & { before: string }; // A closer picture, above the part with this heading
};

const worlds: Record<string, World> = {
  "/engines/godot": {
    scene: "godot",
    alt: "A green valley in the morning: a windmill on its hill, a stream through meadows, cottages and pale mountains in the mist",
    words: "#123c52",
    accent: "#2c6b45",
    soft: "#e2f0e4",
    view: { file: "godot-duel", alt: "A round arena of sand between trees at dusk, a blue and a red flag face each other", before: "Find a match and join a room" },
  },
  "/engines/unity": {
    scene: "unity",
    alt: "A city crossing in the evening after rain: a tram, small cars, lit shop windows and towers going up into blue mist",
    words: "#ffffff",
    accent: "#2c4c9e",
    soft: "#e5eaf9",
    view: { file: "unity-course", alt: "A small white and orange model of an obstacle course with ramps, stairs and jumps", before: "Movement that the server checks" },
  },
  "/engines/web": {
    scene: "web",
    alt: "Small floating islands with gardens and waterfalls above pink clouds, joined by rope bridges",
    words: "#4b2c4a",
    accent: "#a03c62",
    soft: "#fbe8ee",
    view: { file: "web-kitchen", alt: "A lit kitchen counter with a bell and steaming bowls, the orders hang in a row above it", before: "Keep the rules on the server" },
  },
  "/compare/photon": {
    scene: "photon",
    alt: "Sunset over a wide river: a small village with a watermill on the left bank, a tall city with lit windows on the right one",
    words: "#ffffff",
    accent: "#93450f",
    soft: "#fbeadb",
    flags: true,
    choices: {
      ours: { file: "photon-ours", alt: "A village square with a well, market stalls and timber houses" },
      theirs: [{ file: "photon-theirs", alt: "Racing cars leave trails of light on a track in a city at night" }],
    },
  },
  "/compare/nakama": {
    scene: "nakama",
    alt: "An autumn lake in the morning mist: a workshop camp with tents and a crane on the left shore, a great timber hall with lanterns on the right one",
    words: "#1f3a47",
    accent: "#a13f13",
    soft: "#fae6da",
    flags: true,
    choices: {
      ours: { file: "nakama-ours", alt: "A workshop camp by the water with tents, a workbench and a wooden crane" },
      theirs: [{ file: "nakama-theirs", alt: "A long laid table under paper lanterns in a timber hall with a fireplace" }],
    },
  },
  "/compare/playfab": {
    scene: "playfab",
    alt: "A desert at noon: a small oasis with clay houses and a wind pump on the left, a huge container port with yellow cranes on the right",
    words: "#123f4d",
    accent: "#0c6872",
    soft: "#dcf1f2",
    flags: true,
    choices: {
      ours: { file: "playfab-ours", alt: "A small smithy with an open front on a hill, its fire is burning" },
      theirs: [{ file: "playfab-theirs", alt: "A warehouse with high shelves full of boxes and a yellow forklift" }],
    },
  },
  "/compare/colyseus": {
    scene: "colyseus",
    alt: "An old hill town with terracotta roofs on the left in the evening light, a great stone arena with flags on the right",
    words: "#33204f",
    accent: "#a2432a",
    soft: "#fbe7e0",
    flags: true,
    choices: {
      ours: { file: "colyseus-ours", alt: "A world built of small pieces on a map: mountains, woods, a river and houses, with dice and a compass beside it" },
      theirs: [{ file: "colyseus-theirs", alt: "An empty round arena of stone and sand, a ray of light falls into its middle" }],
    },
  },
  "/compare/epic-online-services": {
    scene: "epic",
    alt: "Mountains above a sea of clouds: a small hut with a garden on the left, a long arched bridge going up to a white castle on the right",
    words: "#33285c",
    accent: "#44682a",
    soft: "#e9f1df",
    flags: true,
    choices: {
      ours: { file: "epic-ours", alt: "A wooden hut with a workbench under its roof and a lit window, high above the clouds in the evening" },
      theirs: [{ file: "epic-theirs", alt: "The terrace of a white castle with green banners, high above the clouds" }],
    },
  },
  "/compare/firebase-and-supabase": {
    scene: "storage",
    alt: "Night: a wooden storehouse with open doors and warm light on the left, an open air stage with colored spotlights on the right",
    words: "#ffffff",
    accent: "#8a2f94",
    soft: "#f6e6f8",
    choices: {
      ours: { file: "storage-ours", alt: "A round island full of lights at night, seen from above, its paths meet at a stage in the middle" },
      theirs: [
        { file: "storage-fire", alt: "A round room with a stone fireplace and armchairs in its warm light" },
        { file: "storage-green", alt: "Shelves with glowing green bottles, herbs and a pair of scales" },
      ],
    },
  },
  "/compare/unity-gaming-services": {
    scene: "ghost",
    alt: "Dusk: an empty railway station with overgrown tracks, far behind it the warm lights of a town",
    words: "#ffffff",
    accent: "#45598c",
    soft: "#e6ebf6",
    view: { file: "ghost-roads", alt: "A signpost where three ways part: a paved road, a path into the woods and a wooden bridge", before: "Way 1: keep your server build and change the host" },
  },
  "/guides/godot-matchmaking": {
    scene: "match",
    alt: "A base on a small violet planet at night, two different landers come down to the same round landing pad",
    words: "#ffffff",
    accent: "#5a3fc8",
    soft: "#ebe6fb",
    view: { file: "match-line", alt: "Small colorful cars wait in a long line in the desert, two at a time drive through the gate", before: "How the line works" },
  },
  "/guides/godot-player-accounts": {
    scene: "gate",
    alt: "The open gate of a walled hill town in the evening, two round towers with torches and warm light in the streets behind it",
    words: "#ffffff",
    accent: "#87530f",
    soft: "#f8ecd9",
    view: { file: "gate-keys", alt: "A desk with an open guest book and a quill, behind it a board full of keys", before: "Three things to get right" },
  },
  "/guides/godot-cloud-saves": {
    scene: "vault",
    alt: "Rocky islands above a sea of clouds at sunrise, open treasure chests on them glow with gold",
    words: "#23264f",
    accent: "#a83d63",
    soft: "#fce7ed",
    view: { file: "vault-slots", alt: "Three chests on stone blocks in a dark vault, the one in the middle is open and full of light", before: "Why the version matters" },
  },
  "/guides/godot-multiplayer-without-port-forwarding": {
    scene: "harbor",
    alt: "A calm sea with a lighthouse on its island, two walled harbor towns left and right of it and small boats on their way",
    words: "#0e3b46",
    accent: "#106a78",
    soft: "#def1f3",
    view: { file: "harbor-door", alt: "A great wooden door in a garden wall, light falls through the gap between its two wings", before: "The ways around it" },
  },
  "/guides/server-authoritative-movement": {
    scene: "track",
    alt: "A race track through green hills, lavender and wheat, small cars on it and a balloon above the fields",
    words: "#262a5e",
    accent: "#6547a6",
    soft: "#ece7f8",
    view: { file: "track-wall", alt: "A garden wall with an open gate and a small watchtower beside it", before: "Give the server your level and your rules" },
  },
  "/guides/lag-compensation": {
    scene: "range",
    alt: "Round targets move along a rail on a meadow in the evening sun, each one leaves faint pictures of itself behind",
    words: "#38371f",
    accent: "#9c4f10",
    soft: "#faebdc",
    view: { file: "range-close", alt: "The same target four times in a row, each one fainter than the one before, an arrow hits the last", before: "Step 3: check the shot in the past" },
  },
  "/guides/websocket-webrtc-webtransport": {
    scene: "bridges",
    alt: "Three different bridges across one gorge: an old stone arch, a rope bridge and a white one hung on cables",
    words: "#1c3c3b",
    accent: "#2a6a5c",
    soft: "#e0f0eb",
    view: { file: "bridges-gap", alt: "Loaded carts wait in front of a wooden bridge, a few of its planks are missing", before: "What a lost packet does to a game" },
  },
  "/guides/self-host-a-game-backend": {
    scene: "island",
    alt: "A small island of its own in the evening: a house with lit windows, solar panels, a wind turbine and a boat at the jetty",
    words: "#24384a",
    accent: "#a34d28",
    soft: "#fbe9df",
    view: { file: "island-desk", alt: "A desk with a green lamp under a round window, the moon shines on the sea outside", before: "What you look after from now on" },
  },
  "/guides/open-source-game-backend": {
    scene: "building",
    alt: "A village builds a timber house together, colorful cottages stand around it and small flags hang above",
    words: "#0f3757",
    accent: "#b0371c",
    soft: "#fce6df",
    view: { file: "building-stalls", alt: "Four market stalls side by side, with pots, fabrics, fruit and tools", before: "Which one fits" },
  },
};

export function worldOf(path: string): World {
  const world = worlds[path];

  // A new page needs its own place, the build says so
  if (!world) {
    throw new Error(`${path} has no world in lib/pages/worlds.ts`);
  }

  return world;
}
