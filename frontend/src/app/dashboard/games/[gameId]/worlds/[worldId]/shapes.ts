// A shape of the editor of worlds and its body in the file: the editor turns in degrees and sizes a capsule by its whole height,
// the file turns with a quaternion and keeps half of the straight part, like the server

import type { WorldBody } from "@/lib/world-file";

export type Vec = [number, number, number];

export type Kind = "box" | "sphere" | "capsule" | "cylinder";

export type Motion = "still" | "dynamic" | "kinematic";

export type Shape = {
  id: number; // Only for the editor, the file has none
  name: string;
  kind: Kind;
  position: Vec;
  turn: Vec; // Degrees around x, y and z
  size: Vec; // Of a box
  radius: number; // Of the others
  height: number; // Of a capsule or a cylinder, end to end
  motion: Motion;
  key: string;
  mass: number;
};

export const maxObjects = 256;
export const keyPattern = /^[A-Za-z0-9_-]{1,64}$/;

const radians = (degrees: number) => (degrees * Math.PI) / 180;
const degrees = (value: number) => Math.round(((value * 180) / Math.PI) * 100) / 100;

// The order of three, x then y then z
function quaternion([x, y, z]: Vec): [number, number, number, number] {
  const [c1, c2, c3] = [Math.cos(radians(x) / 2), Math.cos(radians(y) / 2), Math.cos(radians(z) / 2)];
  const [s1, s2, s3] = [Math.sin(radians(x) / 2), Math.sin(radians(y) / 2), Math.sin(radians(z) / 2)];

  return [s1 * c2 * c3 + c1 * s2 * s3, c1 * s2 * c3 - s1 * c2 * s3, c1 * c2 * s3 + s1 * s2 * c3, c1 * c2 * c3 - s1 * s2 * s3];
}

function euler([x, y, z, w]: [number, number, number, number]): Vec {
  const m11 = 1 - 2 * (y * y + z * z);
  const m12 = 2 * (x * y - z * w);
  const m13 = 2 * (x * z + y * w);
  const m22 = 1 - 2 * (x * x + z * z);
  const m23 = 2 * (y * z - x * w);
  const m32 = 2 * (y * z + x * w);
  const m33 = 1 - 2 * (x * x + y * y);
  const turnY = Math.asin(Math.min(Math.max(m13, -1), 1));

  return Math.abs(m13) < 0.9999999 ? [degrees(Math.atan2(-m23, m33)), degrees(turnY), degrees(Math.atan2(-m12, m11))] : [degrees(Math.atan2(m32, m22)), degrees(turnY), 0];
}

export function toBody(shape: Shape): WorldBody {
  let body: WorldBody["shape"];

  switch (shape.kind) {
    case "box":
      body = { type: "box", halfExtents: [shape.size[0] / 2, shape.size[1] / 2, shape.size[2] / 2] };
      break;
    case "sphere":
      body = { type: "sphere", radius: shape.radius };
      break;
    case "capsule":
      body = { type: "capsule", radius: shape.radius, halfHeight: Math.max(shape.height / 2 - shape.radius, 0.01) };
      break;
    case "cylinder":
      body = { type: "cylinder", radius: shape.radius, halfHeight: shape.height / 2 };
      break;
  }

  return {
    name: shape.name,
    position: shape.position,
    rotation: quaternion(shape.turn),
    shape: body,
    ...(shape.motion === "still" ? {} : { motion: shape.motion, key: shape.key, mass: shape.mass }),
  };
}

// A body the editor can't change, a mesh or a terrain, gives null: a world of the panel never has one
export function fromBody(body: WorldBody, id: number): Shape | null {
  const shape = body.shape;
  const base = { id, name: body.name, position: body.position, turn: euler(body.rotation), size: [1, 1, 1] as Vec, radius: 0.5, height: 1 };
  const motion = { motion: (body.motion ?? "still") as Motion, key: body.key ?? "", mass: body.mass ?? 1 };

  switch (shape.type) {
    case "box":
      return { ...base, ...motion, kind: "box", size: [shape.halfExtents[0] * 2, shape.halfExtents[1] * 2, shape.halfExtents[2] * 2] };
    case "sphere":
      return { ...base, ...motion, kind: "sphere", radius: shape.radius };
    case "capsule":
      return { ...base, ...motion, kind: "capsule", radius: shape.radius, height: (shape.halfHeight + shape.radius) * 2 };
    case "cylinder":
      return { ...base, ...motion, kind: "cylinder", radius: shape.radius, height: shape.halfHeight * 2 };
    default:
      return null;
  }
}

export function newKey() {
  return Array.from(crypto.getRandomValues(new Uint8Array(6)), (byte) => byte.toString(16).padStart(2, "0")).join("");
}

// What the bar adds: a shape standing on the ground where the camera looks, named after its kind
export const presets: { id: string; label: string; make: (at: Vec) => Omit<Shape, "id" | "name"> }[] = [
  { id: "Box", label: "Box", make: ([x, , z]) => ({ kind: "box", position: [x, 0.5, z], turn: [0, 0, 0], size: [1, 1, 1], radius: 0.5, height: 1, motion: "still", key: "", mass: 1 }) },
  { id: "Sphere", label: "Sphere", make: ([x, , z]) => ({ kind: "sphere", position: [x, 0.5, z], turn: [0, 0, 0], size: [1, 1, 1], radius: 0.5, height: 1, motion: "still", key: "", mass: 1 }) },
  {
    id: "Capsule",
    label: "Capsule",
    make: ([x, , z]) => ({ kind: "capsule", position: [x, 0.9, z], turn: [0, 0, 0], size: [1, 1, 1], radius: 0.4, height: 1.8, motion: "still", key: "", mass: 1 }),
  },
  {
    id: "Cylinder",
    label: "Cylinder",
    make: ([x, , z]) => ({ kind: "cylinder", position: [x, 1, z], turn: [0, 0, 0], size: [1, 1, 1], radius: 0.5, height: 2, motion: "still", key: "", mass: 1 }),
  },
  { id: "Ramp", label: "Ramp", make: ([x, , z]) => ({ kind: "box", position: [x, 0.8, z], turn: [-15, 0, 0], size: [4, 0.4, 6], radius: 0.5, height: 1, motion: "still", key: "", mass: 1 }) },
];

export function nextName(shapes: Shape[], base: string) {
  let index = 1;

  while (shapes.some((shape) => shape.name === `${base} ${index}`)) {
    index++;
  }

  return `${base} ${index}`;
}
