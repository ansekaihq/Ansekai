export type ModelName = "world";

export type Preset = {
  file: string;
  size: number; // Largest side after fitting
  view: [number, number, number]; // Where the camera sits, the model is at the center
  fov: number;
  lift?: number; // Moves the model up after centering
  shadow?: boolean;
  rise?: boolean; // Each cell of the model grows out of the ground in turn
  light?: number; // How bright the surroundings are
};

export const presets: Record<ModelName, Preset> = {
  world: { file: "hex-world.glb", size: 17, view: [5, 9.5, 15], fov: 26, lift: 1.9, shadow: true, rise: true, light: 0.6 },
};
