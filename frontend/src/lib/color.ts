// Colors as the panel handles them: #rrggbb outside, hue, strength and light where a hand picks one
export type Hsv = { h: number; s: number; v: number }; // 0 to 360, 0 to 1, 0 to 1

export const isHex = (text: string) => /^#[0-9a-f]{6}$/.test(text);

const channels = (hex: string) => [1, 3, 5].map((at) => parseInt(hex.slice(at, at + 2), 16) / 255);

export function fromHsv({ h, s, v }: Hsv) {
  const channel = (n: number) => {
    const k = (n + h / 60) % 6;

    return Math.round(255 * (v - v * s * Math.max(0, Math.min(k, 4 - k, 1))));
  };

  return `#${[5, 3, 1].map((n) => channel(n).toString(16).padStart(2, "0")).join("")}`;
}

export function toHsv(hex: string): Hsv {
  const [r, g, b] = isHex(hex) ? channels(hex) : [0, 0, 0];
  const most = Math.max(r, g, b);
  const spread = most - Math.min(r, g, b);
  const turn = spread === 0 ? 0 : most === r ? ((g - b) / spread + 6) % 6 : most === g ? (b - r) / spread + 2 : (r - g) / spread + 4;

  return { h: turn * 60, s: most === 0 ? 0 : spread / most, v: most };
}

function light(hex: string) {
  const [r, g, b] = channels(hex).map((value) => (value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4));

  return r * 0.2126 + g * 0.7152 + b * 0.0722;
}

// How well one color can be read on another, 1 is not at all and 21 is black on white. The server counts the same way
export function contrast(one: string, other: string) {
  const [low, high] = [light(one), light(other)].sort((a, b) => a - b);

  return (high + 0.05) / (low + 0.05);
}

export const lettersOn = (color: string) => (contrast(color, "#17151f") >= contrast(color, "#ffffff") ? "#17151f" : "#ffffff");
