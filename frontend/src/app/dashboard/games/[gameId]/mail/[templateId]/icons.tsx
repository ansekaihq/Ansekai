import type { ReactNode } from "react";

import type { PartType } from "../templates";

const paths = {
  heading: <path d="M6 5v14M18 5v14M6 12h12" />,
  text: <path d="M4 7h16M4 12h16M4 17h9" />,
  button: (
    <>
      <rect x="3" y="7" width="18" height="10" rx="5" />
      <path d="M9 12h6" />
    </>
  ),
  code: (
    <>
      <rect x="3" y="6" width="18" height="12" rx="3" />
      <path d="M7 12h.01M12 12h.01M17 12h.01" />
    </>
  ),
  image: (
    <>
      <rect x="3" y="4" width="18" height="16" rx="4" />
      <path d="M4 17l5-5 4 4 3-3 4 4" />
    </>
  ),
  qr: (
    <>
      <rect x="4" y="4" width="6" height="6" rx="1.500" />
      <rect x="14" y="4" width="6" height="6" rx="1.500" />
      <rect x="4" y="14" width="6" height="6" rx="1.500" />
      <path d="M14 14h2.500M20 14v2.500M14 20v-2M17.500 17.500H20V20h-2.500" />
    </>
  ),
  color: (
    <>
      <path d="M12 4c4 4.500 6 7.300 6 10a6 6 0 01-12 0c0-2.700 2-5.500 6-10z" />
      <path d="M9.500 14.500A2.500 2.500 0 0012 17" />
    </>
  ),
  line: <path d="M4 12h16" />,
  space: <path d="M5 5h14M5 19h14M12 9v6" />,
  layers: <path d="M12 4l8 4-8 4-8-4zM4 13l8 4 8-4" />,
  parameters: <path d="M8 5c-3 0-2 3-2 5 0 1-1 2-2 2 1 0 2 1 2 2 0 2-1 5 2 5M16 5c3 0 2 3 2 5 0 1 1 2 2 2-1 0-2 1-2 2 0 2 1 5-2 5" />,
  settings: (
    <>
      <path d="M4 8h9M18 8h2M4 16h2M11 16h9" />
      <circle cx="15.500" cy="8" r="2.500" />
      <circle cx="8.500" cy="16" r="2.500" />
    </>
  ),
  grip: <path d="M9 6h.01M15 6h.01M9 12h.01M15 12h.01M9 18h.01M15 18h.01" />,
  copy: (
    <>
      <rect x="8" y="8" width="12" height="12" rx="3" />
      <path d="M16 8V6a2 2 0 00-2-2H6a2 2 0 00-2 2v8a2 2 0 002 2h2" />
    </>
  ),
  trash: <path d="M5 7h14M10 7V5h4v2M7 7l1 12h8l1-12" />,
  down: <path d="M7 10l5 5 5-5" />,
  back: <path d="M14 6l-6 6 6 6" />,
  undo: <path d="M9 7L5 11l4 4M5 11h9a5 5 0 010 10h-2" />,
  redo: <path d="M15 7l4 4-4 4M19 11h-9a5 5 0 000 10h2" />,
  plus: <path d="M12 5v14M5 12h14" />,
  close: <path d="M6 6l12 12M18 6L6 18" />,
  computer: (
    <>
      <rect x="3" y="5" width="18" height="12" rx="2.500" />
      <path d="M9 21h6" />
    </>
  ),
  phone: <rect x="7" y="3" width="10" height="18" rx="3" />,
  eye: (
    <>
      <path d="M3 12c2-4 5-6 9-6s7 2 9 6c-2 4-5 6-9 6s-7-2-9-6z" />
      <circle cx="12" cy="12" r="2.500" />
    </>
  ),
  left: <path d="M4 6h16M4 12h9M4 18h13" />,
  center: <path d="M4 6h16M8 12h8M6 18h12" />,
  right: <path d="M4 6h16M11 12h9M7 18h13" />,
  place: (
    <>
      <rect x="4" y="4" width="16" height="16" rx="4" />
      <path d="M4 9h16" />
    </>
  ),
  link: <path d="M10 14a4 4 0 006 0l3-3a4 4 0 00-6-6l-1 1M14 10a4 4 0 00-6 0l-3 3a4 4 0 006 6l1-1" />,
} satisfies Record<PartType, ReactNode> & Record<string, ReactNode>;

export type IconName = keyof typeof paths;

export function Icon({ name, size = 18 }: { name: IconName; size?: number }) {
  return (
    <svg viewBox="0 0 24 24" width={size} height={size} fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      {paths[name]}
    </svg>
  );
}
