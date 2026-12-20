// The file of a world as the server keeps it (docs/worlds.md): "AWLD", the format, the JSON of the bodies and the binary data after it
// The server checked every number before it kept the file, this only reads it to draw it

export type WorldShape =
  | { type: "box"; halfExtents: [number, number, number] }
  | { type: "sphere"; radius: number }
  | { type: "capsule" | "cylinder"; radius: number; halfHeight: number }
  | { type: "convex"; points: Float32Array }
  | { type: "mesh"; vertices: Float32Array; indices: Uint32Array }
  | { type: "heightfield"; size: number; scale: [number, number, number]; samples: Float32Array };

export type WorldBody = {
  name: string;
  position: [number, number, number];
  rotation: [number, number, number, number];
  shape: WorldShape;
};

type Part = { offset: number; count: number };

export function readWorld(buffer: ArrayBuffer): WorldBody[] {
  const view = new DataView(buffer);
  const magic = new TextDecoder().decode(new Uint8Array(buffer, 0, 4));

  if (buffer.byteLength < 12 || magic !== "AWLD" || view.getUint32(4, true) !== 1) {
    throw new Error("not the file of a world");
  }

  const size = view.getUint32(8, true);
  const document = JSON.parse(new TextDecoder().decode(new Uint8Array(buffer, 12, size)));
  const start = Math.ceil((12 + size) / 4) * 4;
  // Copies, so the arrays are aligned whatever the offset of the data
  const floats = (part: Part, per: number) => new Float32Array(buffer.slice(start + part.offset, start + part.offset + part.count * per * 4));
  const indices = (part: Part) => new Uint32Array(buffer.slice(start + part.offset, start + part.offset + part.count * 4));

  return (document.bodies as Record<string, unknown>[]).map((body) => {
    const shape = body.shape as Record<string, unknown>;
    let read: WorldShape;

    switch (shape.type) {
      case "convex":
        read = { type: "convex", points: floats(shape.points as Part, 3) };
        break;
      case "mesh":
        read = { type: "mesh", vertices: floats(shape.vertices as Part, 3), indices: indices(shape.indices as Part) };
        break;
      case "heightfield":
        read = { type: "heightfield", size: shape.size as number, scale: shape.scale as [number, number, number], samples: floats(shape.samples as Part, 1) };
        break;
      default:
        read = shape as WorldShape;
    }

    return {
      name: (body.name as string) ?? "",
      position: body.position as [number, number, number],
      rotation: (body.rotation as [number, number, number, number]) ?? [0, 0, 0, 1],
      shape: read,
    };
  });
}
