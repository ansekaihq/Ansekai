const tones = ["#ffe0d2", "#d5e9f6", "#e4dff7", "#dbf3e0", "#fbeccb", "#d6f1ee", "#f6dfe9"];

const timeSteps: [Intl.RelativeTimeFormatUnit, number][] = [
  ["year", 31536000],
  ["month", 2592000],
  ["day", 86400],
  ["hour", 3600],
  ["minute", 60],
];

const relativeTime = new Intl.RelativeTimeFormat("en", { numeric: "auto" });

// The same text always gets the same color
// A guest has no email, it is named by the start of its id everywhere in the panel
export function playerName(player: { id: string; email: string | null }) {
  return player.email ?? `Guest ${player.id.slice(0, 8)}`;
}

export function toneOf(text: string) {
  const sum = [...text].reduce((total, letter) => total + letter.charCodeAt(0), 0);

  return tones[sum % tones.length];
}

export function timeAgo(date: string | null) {
  if (!date) {
    return "Never";
  }

  const seconds = (new Date(date).getTime() - Date.now()) / 1000;

  for (const [unit, size] of timeSteps) {
    if (Math.abs(seconds) >= size) {
      return relativeTime.format(Math.round(seconds / size), unit);
    }
  }

  return "Just now";
}

// What a JSON value is, in words a game developer would use
export function typeOf(value: unknown) {
  if (Array.isArray(value)) {
    return "list";
  }

  return value === null ? "null" : typeof value === "object" ? "object" : typeof value === "string" ? "text" : typeof value;
}

const byteUnits: [string, number][] = [
  ["GB", 1e9],
  ["MB", 1e6],
  ["KB", 1e3],
];

// Plans are sold in thousands, so a megabyte here is the same megabyte as on the plan page
export function bytes(value: number) {
  for (const [unit, size] of byteUnits) {
    // Right below a unit reads better as that unit, 999.8 MB would round to 1000 MB
    if (value >= size * 0.9995) {
      return `${(value / size).toFixed(value >= 100 * size ? 0 : 1).replace(/\.0$/, "")} ${unit}`;
    }
  }

  return `${value} B`;
}
