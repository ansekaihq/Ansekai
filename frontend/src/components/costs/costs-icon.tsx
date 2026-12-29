import type { ServiceId } from "@/lib/costs";

const loops = "M5 11a7 7 0 0112-4l2 2M19 13a7 7 0 01-12 4l-2-2M19 5v4h-4M5 19v-4h4";

const paths: Record<ServiceId | "search" | "back" | "down", string> = {
  rooms: "M4 11l8-7 8 7v8a1 1 0 01-1 1H5a1 1 0 01-1-1zM10 20v-5h4v5",
  plugins: "M9 4a2 2 0 014 0v2h4v4h2a2 2 0 010 4h-2v5h-5v-2a2 2 0 00-4 0v2H4v-5h2a2 2 0 000-4H4V6h5z",
  realtime: "M3 12h4l3-7 4 14 3-7h4",
  files: "M12 4v11M7 11l5 5 5-5M5 20h14",
  mails: "M4 6h16v12H4zM4 8l8 5.5L20 8",
  loops,
  mixed: loops,
  search: "M17.5 11a6.5 6.5 0 11-13 0 6.5 6.5 0 0113 0zM16 16l4 4",
  back: "M14 6l-6 6 6 6",
  down: "M7 10l5 5 5-5",
};

export function CostsIcon({ name, size = 20 }: { name: keyof typeof paths; size?: number }) {
  return (
    <svg viewBox="0 0 24 24" width={size} height={size} fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" style={{ flex: "none" }} aria-hidden="true">
      <path d={paths[name]} />
    </svg>
  );
}
