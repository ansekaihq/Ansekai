// The binary format of rooms, the same as the one of the server: a tag, then the value
// Whole numbers are varints, text and lists start with their length and a vector is three floats

const tags = { nil: 0, false: 1, true: 2, int: 3, float: 4, text: 5, list: 6, map: 7, vector: 8 } as const;
const maxDepth = 32;
const encoder = new TextEncoder();
const decoder = new TextDecoder();

// Packets of rooms, the first byte says what a packet is
/** @internal */
export const packets = {
  call: 0x81,
  input: 0x82,
  ack: 0x83,
  pong: 0x84,
  reply: 0x91,
  event: 0x92,
  state: 0x93,
  ping: 0x94,
} as const;

// A vector of the room, anteiku.room.state and messages carry it in twelve bytes, Luau sees a vector
export class Vector3 {
  constructor(
    public x: number,
    public y: number,
    public z: number,
  ) {}
}

// The writer and the reader stay out of the types a game sees, they are only for the rooms of the SDK
/** @internal */
export class WireWriter {
  private buffer: Uint8Array<ArrayBuffer> = new Uint8Array(64);
  private view = new DataView(this.buffer.buffer);
  private size = 0;

  private room(bytes: number) {
    if (this.size + bytes <= this.buffer.length) {
      return;
    }

    let length = this.buffer.length * 2;

    while (length < this.size + bytes) {
      length *= 2;
    }

    const grown = new Uint8Array(length);

    grown.set(this.buffer.subarray(0, this.size));
    this.buffer = grown;
    this.view = new DataView(grown.buffer);
  }

  byte(value: number): this {
    this.room(1);
    this.buffer[this.size++] = value;
    return this;
  }

  varint(value: number): this {
    while (value >= 0x80) {
      this.byte((value % 0x80) | 0x80);
      value = Math.floor(value / 0x80);
    }

    return this.byte(value);
  }

  f32(value: number): this {
    this.room(4);
    this.view.setFloat32(this.size, value, true);
    this.size += 4;
    return this;
  }

  f64(value: number): this {
    this.room(8);
    this.view.setFloat64(this.size, value, true);
    this.size += 8;
    return this;
  }

  text(value: string): this {
    const bytes = encoder.encode(value);

    this.varint(bytes.length);
    this.room(bytes.length);
    this.buffer.set(bytes, this.size);
    this.size += bytes.length;
    return this;
  }

  // Anything JSON holds and Vector3, undefined goes like null
  value(value: unknown, depth = 0): this {
    if (depth > maxDepth) {
      throw new Error("a value goes 32 levels deep at most");
    }

    if (value === null || value === undefined) {
      return this.byte(tags.nil);
    }

    if (typeof value === "boolean") {
      return this.byte(value ? tags.true : tags.false);
    }

    if (typeof value === "number") {
      if (Number.isSafeInteger(value) && !Object.is(value, -0)) {
        return this.byte(tags.int).varint(value < 0 ? -value * 2 - 1 : value * 2);
      }

      return this.byte(tags.float).f64(value);
    }

    if (typeof value === "string") {
      return this.byte(tags.text).text(value);
    }

    if (value instanceof Vector3) {
      return this.byte(tags.vector).f32(value.x).f32(value.y).f32(value.z);
    }

    if (Array.isArray(value)) {
      this.byte(tags.list).varint(value.length);
      value.forEach((item) => this.value(item, depth + 1));
      return this;
    }

    const entries = Object.entries(value as Record<string, unknown>).filter(([, item]) => item !== undefined);

    this.byte(tags.map).varint(entries.length);

    for (const [key, item] of entries) {
      this.text(key).value(item, depth + 1);
    }

    return this;
  }

  bytes(): Uint8Array<ArrayBuffer> {
    return this.buffer.slice(0, this.size);
  }
}

/** @internal */
export class WireReader {
  private readonly view: DataView;
  offset = 0;

  constructor(private readonly data: Uint8Array) {
    this.view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  }

  get done(): boolean {
    return this.offset >= this.data.length;
  }

  private need(bytes: number) {
    if (this.offset + bytes > this.data.length) {
      throw new Error("a packet of the room is broken");
    }
  }

  byte(): number {
    this.need(1);
    return this.data[this.offset++]!;
  }

  varint(): number {
    let value = 0;
    let scale = 1;

    for (;;) {
      const part = this.byte();

      value += (part & 0x7f) * scale;

      if (part < 0x80) {
        return value;
      }

      scale *= 0x80;
    }
  }

  f32(): number {
    this.need(4);

    const value = this.view.getFloat32(this.offset, true);

    this.offset += 4;
    return value;
  }

  f64(): number {
    this.need(8);

    const value = this.view.getFloat64(this.offset, true);

    this.offset += 8;
    return value;
  }

  text(): string {
    const size = this.varint();

    this.need(size);

    const value = decoder.decode(this.data.subarray(this.offset, this.offset + size));

    this.offset += size;
    return value;
  }

  value(depth = 0): unknown {
    if (depth > maxDepth) {
      throw new Error("a packet of the room is broken");
    }

    const tag = this.byte();

    switch (tag) {
      case tags.nil:
        return null;
      case tags.false:
        return false;
      case tags.true:
        return true;
      case tags.int: {
        const raw = this.varint();

        return raw % 2 === 0 ? raw / 2 : -(raw + 1) / 2;
      }
      case tags.float:
        return this.f64();
      case tags.text:
        return this.text();
      case tags.vector:
        return new Vector3(this.f32(), this.f32(), this.f32());
      case tags.list: {
        const count = this.varint();
        const items: unknown[] = [];

        for (let index = 0; index < count; index++) {
          items.push(this.value(depth + 1));
        }

        return items;
      }
      case tags.map: {
        const count = this.varint();
        const items: Record<string, unknown> = {};

        for (let index = 0; index < count; index++) {
          const key = this.text();

          items[key] = this.value(depth + 1);
        }

        return items;
      }
      default:
        throw new Error("a packet of the room is broken");
    }
  }
}
