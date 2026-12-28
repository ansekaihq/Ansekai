// The places a game jam can stand in, the admin picks one for each. They were made for the jams, see public/jams/CREDITS.md
// Every one is public/jams/<id>.webp, with -small for narrow windows and -tall for places that are taller than wide
export type JamScene = {
  id: string; // What the server keeps
  alt: string;
  sky: string; // Stands there until the picture is loaded
  deep: string; // White text stands on it, and it is text on white
  middle: number; // Where its main thing lies from the left, in percent. A narrow place shows that part
};

export const jamScenes: JamScene[] = [
  { id: "sky-harbor", alt: "Three patched airships at the jetties of a floating rock above the clouds, with a windsock and a signal tower", sky: "#b2c3cd", deep: "#7a3a2a", middle: 60 },
  { id: "lantern-fair", alt: "A night fair in a mountain town, paper lanterns rise from its stalls and shine in a quiet pond", sky: "#181f54", deep: "#1d1c56", middle: 62 },
  { id: "treehouse-town", alt: "A town of round treehouses in giant old trees, joined by rope bridges and pulley lifts", sky: "#7d8974", deep: "#24502f", middle: 61 },
  { id: "rocket-yard", alt: "A half built round rocket in its scaffolding, with cranes and a small observatory in the desert", sky: "#b1c0c3", deep: "#7a3a14", middle: 68 },
  { id: "arcade-pier", alt: "A long wooden pier in the pink evening with colorful arcade halls and a carousel at its end", sky: "#cabbca", deep: "#7a2f52", middle: 45 },
  { id: "aurora-camp", alt: "Log cabins with warm windows around a frozen lake, green northern lights above the mountains", sky: "#23445e", deep: "#123153", middle: 64 },
  { id: "toy-railway", alt: "A little red train on a bridge of toy blocks, between block towers and round trees", sky: "#a1c8e9", deep: "#1f4f8f", middle: 58 },
  { id: "reef-village", alt: "Glass domes with gardens between corals under the sea, small round submarines beside them", sky: "#317e86", deep: "#0c4f55", middle: 60 },
  { id: "clockwork-town", alt: "A tall clock tower with open brass gears above a town of turning cogs and copper pipes", sky: "#b7c3cd", deep: "#5a3714", middle: 69 },
  { id: "carnival-hill", alt: "A lit ferris wheel and striped tents on a green hill in the evening", sky: "#7270bc", deep: "#3d2470", middle: 68 },
  { id: "kite-canyon", alt: "Large colorful kites above a red rock canyon with a natural arch and a rope camp on its ledge", sky: "#9fbbc9", deep: "#7c2f1c", middle: 70 },
  { id: "rice-terraces", alt: "Curved rice terraces full of water at sunrise, with thatched houses on stilts and a water wheel", sky: "#c1d0de", deep: "#2c5530", middle: 65 },
  { id: "robot-garage", alt: "A friendly round robot, half assembled under the open roof of a repair yard", sky: "#9ec3dd", deep: "#26425a", middle: 62 },
  { id: "pirate-cove", alt: "A wooden sailing ship is being repaired on the beach of a hidden cove, a crooked tavern on the rock", sky: "#b5c9d2", deep: "#6b2c1a", middle: 62 },
  { id: "banner-field", alt: "A meadow before a small white castle, with colorful tents, a dueling ring and long banners", sky: "#96c2e0", deep: "#28532c", middle: 69 },
  { id: "moon-base", alt: "White domes with orange windows and a greenhouse on the moon, a big blue planet above them", sky: "#132346", deep: "#1b2550", middle: 66 },
  { id: "mushroom-glade", alt: "Giant glowing mushrooms with doors and windows beside a stream at twilight", sky: "#877abd", deep: "#452a72", middle: 66 },
  { id: "volcano-forge", alt: "A great open forge in the side of a sleeping volcano, thin streams of lava run through its stone channels", sky: "#78576e", deep: "#4a1f33", middle: 62 },
  { id: "rooftop-garden", alt: "Gardens, pigeon lofts and plank bridges on the rooftops of an old city at golden hour", sky: "#ecc9a4", deep: "#7a3d1f", middle: 64 },
  { id: "book-canyon", alt: "A valley between cliffs of huge stacked books, with a waterfall and reading balconies", sky: "#a6b9bc", deep: "#24443d", middle: 17 },
];

export function scenePicture({ id }: JamScene, size: "" | "-small" | "-tall" = "") {
  return `/jams/${id}${size}.webp`;
}

// A jam without a picture of its own still has one, always the same and mostly another one than the jam beside it
export function sceneOf(jam: { scene: string; slug: string }): JamScene {
  const sum = [...jam.slug].reduce((total, letter) => total + letter.charCodeAt(0), 0);

  return jamScenes.find((scene) => scene.id === jam.scene) ?? jamScenes[sum % jamScenes.length];
}
