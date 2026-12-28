import { useMemo } from "react";
import { encode } from "uqr";

// A QR code as the server draws it into a mail (src/game_mail/qr_picture.cpp), with the same numbers. Here it is an SVG that follows every change at once
export type QrDots = "square" | "soft" | "round" | "smooth";
export type QrEyes = "square" | "soft" | "round" | "drop";

const quiet = 4; // The empty squares around it, a camera finds its edge by them
const hole = 0.22; // Of a side, the place of a logo
const mostText = 200;

type Corners = [number, number, number, number]; // The radii from the top left one around

function box(x: number, y: number, side: number, [a, b, c, d]: Corners) {
  const turn = (radius: number, dx: number, dy: number) => (radius > 0 ? `a${radius} ${radius} 0 0 1 ${dx} ${dy}` : "");

  return `M${x + a} ${y}h${side - a - b}${turn(b, b, b)}v${side - b - c}${turn(c, -c, c)}h${c + d - side}${turn(d, -d, -d)}v${a + d - side}${turn(a, a, -a)}z`;
}

const all = (radius: number): Corners => [radius, radius, radius, radius];

// Where the ring of an eye is empty the way runs backwards by the rule for even and odd
export function eyePath(shape: QrEyes, x: number, y: number, right: boolean, below: boolean) {
  const part = (inset: number, radius: number) => {
    const side = 7 - inset * 2;
    const radii = all(shape === "round" ? side / 2 : shape === "square" ? 0 : radius);

    if (shape === "drop") {
      radii[below ? 1 : right ? 3 : 2] = 0; // It points to the middle of the code
    }

    return box(x + inset, y + inset, side, radii);
  };
  const soft = shape === "drop" ? 2.8 : 2.2;

  return part(0, soft) + part(1, soft - 1) + part(2, shape === "drop" ? 1.4 : 1);
}

export function dotsPath(shape: QrDots, side: number, dark: (x: number, y: number) => boolean, from = 0) {
  const paths: string[] = [];

  for (let y = 0; y < side; y++) {
    for (let x = 0; x < side; x++) {
      if (!dark(x, y)) {
        continue;
      }

      const free = (dx: number, dy: number) => (!dark(x + dx, y) && !dark(x, y + dy) ? 0.5 : 0);

      paths.push(
        shape === "square"
          ? box(x + from, y + from, 1, all(0))
          : shape === "smooth"
            ? box(x + from, y + from, 1, [free(-1, -1), free(1, -1), free(1, 1), free(-1, 1)])
            : box(x + from + 0.02, y + from + 0.02, 0.96, all(shape === "soft" ? 0.3 : 0.48)),
      );
    }
  }

  return paths.join("");
}

type QrPictureProps = { holds: string; dots: QrDots; eyes: QrEyes; ink: string; accent: string; fill: string; logo?: string };

export function QrPicture({ holds, dots, eyes, ink, accent, fill, logo }: QrPictureProps) {
  const drawn = useMemo(() => {
    const bytes = [...new TextEncoder().encode(holds || "https://yourgame.com")].slice(0, mostText);
    const code = encode(bytes, { ecc: logo ? "H" : "M", border: 0 });
    const side = code.size;
    const empty = logo ? Math.max(5, Math.round(side * hole) | 1) : 0;
    const start = (side - empty) / 2;
    const dark = (x: number, y: number) => {
      const eye = (x < 7 && y < 7) || (x >= side - 7 && y < 7) || (x < 7 && y >= side - 7);
      const below = x >= start && x < start + empty && y >= start && y < start + empty;

      return !eye && !below && !!code.data[y]?.[x];
    };

    return {
      side,
      logo: { at: start + quiet + 0.5, side: empty - 1 },
      dots: dotsPath(dots, side, dark, quiet),
      eyes: eyePath(eyes, quiet, quiet, false, false) + eyePath(eyes, side - 7 + quiet, quiet, true, false) + eyePath(eyes, quiet, side - 7 + quiet, false, true),
    };
  }, [holds, dots, eyes, logo]);
  const whole = drawn.side + quiet * 2;
  const round = dots === "square" ? 0 : drawn.logo.side * 0.2;

  return (
    <svg viewBox={`0 0 ${whole} ${whole}`} style={{ display: "block", width: "100%", background: fill }} aria-hidden="true">
      <path d={drawn.dots} fill={ink} />
      <path d={drawn.eyes} fill={accent} fillRule="evenodd" />
      {logo && (
        <image
          href={logo}
          x={drawn.logo.at}
          y={drawn.logo.at}
          width={drawn.logo.side}
          height={drawn.logo.side}
          preserveAspectRatio="xMidYMid meet"
          style={{ clipPath: `inset(0 round ${round}px)` }}
        />
      )}
    </svg>
  );
}
