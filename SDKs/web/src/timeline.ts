// Snapshots of something by the time of the room, to draw it smoothly a little behind the server
// Draw at room.renderTime() and a shot sent with that time is checked by the room against the same moment
export type Moment<Value> = { before: Value; after: Value; amount: number };

const defaultKept = 1; // Seconds, the room keeps its history this long too

export class Timeline<Value> {
  private readonly entries: { time: number; value: Value }[] = [];
  private readonly kept: number;

  constructor(keptSeconds = defaultKept) {
    this.kept = keptSeconds;
  }

  // Add a snapshot, one older than the newest is put in its place, the ones older than the kept time go
  push(time: number, value: Value): void {
    let index = this.entries.length;

    while (index > 0 && this.entries[index - 1]!.time > time) {
      index--;
    }

    this.entries.splice(index, 0, { time, value });

    const newest = this.entries.at(-1)!.time;

    while (this.entries.length > 2 && this.entries[0]!.time < newest - this.kept) {
      this.entries.shift();
    }
  }

  // The two snapshots around a time and how far it is between them, 0 is before and 1 is after
  // Before the first one or after the last one both sides are that one, null when there is nothing yet
  at(time: number): Moment<Value> | null {
    const first = this.entries[0];
    const last = this.entries.at(-1);

    if (!first || !last) {
      return null;
    }

    if (time <= first.time) {
      return { before: first.value, after: first.value, amount: 0 };
    }

    if (time >= last.time) {
      return { before: last.value, after: last.value, amount: 1 };
    }

    let index = this.entries.length - 1;

    while (this.entries[index - 1]!.time > time) {
      index--;
    }

    const before = this.entries[index - 1]!;
    const after = this.entries[index]!;

    return { before: before.value, after: after.value, amount: (time - before.time) / (after.time - before.time) };
  }

  // The newest snapshot, null when there is none
  latest(): Value | null {
    return this.entries.at(-1)?.value ?? null;
  }

  clear(): void {
    this.entries.length = 0;
  }
}

// A number between two others, for the amount of a moment
export function lerp(from: number, to: number, amount: number): number {
  return from + (to - from) * amount;
}
