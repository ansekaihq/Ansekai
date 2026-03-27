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
