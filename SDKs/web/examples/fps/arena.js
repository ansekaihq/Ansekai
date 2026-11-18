// The layout of the arena, the same boxes the room adds to its physics world in On start, so a wall here stops a shot there
// A box is its center and its full size, in meters, y is up and the floor is at 0

export const size = 64; // The floor, walls stand on its edges

export const boxes = [
  { at: [0, 2, -32], size: [64, 4, 1], kind: "wall" },
  { at: [0, 2, 32], size: [64, 4, 1], kind: "wall" },
  { at: [-32, 2, 0], size: [1, 4, 64], kind: "wall" },
  { at: [32, 2, 0], size: [1, 4, 64], kind: "wall" },
  { at: [0, 1.5, 0], size: [6, 3, 6], kind: "tower" },
  { at: [-14, 1, -14], size: [4, 2, 8], kind: "cover" },
  { at: [14, 1, 14], size: [4, 2, 8], kind: "cover" },
  { at: [-14, 1, 14], size: [8, 2, 4], kind: "cover" },
  { at: [14, 1, -14], size: [8, 2, 4], kind: "cover" },
  { at: [0, 1, -20], size: [10, 2, 2], kind: "crate" },
  { at: [0, 1, 20], size: [10, 2, 2], kind: "crate" },
  { at: [-22, 1.5, 0], size: [2, 3, 10], kind: "pillar" },
  { at: [22, 1.5, 0], size: [2, 3, 10], kind: "pillar" },
];

// What the room checks: the eye of a player, how far it may walk and where it may stand
export const eye = 1.6;
export const radius = 0.35;
export const speed = 6.5; // The room lets 8 m a second through, a little room for a late packet
export const bounds = 31;
export const fireEvery = 0.12; // Seconds, the room refuses shots faster than this
export const range = 120;
