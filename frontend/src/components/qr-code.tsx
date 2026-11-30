import { encode } from "uqr";

// A QR code with round dots, soft corners and the mark of Ansekai in the middle.
// The highest error correction lets the mark cover the center, phones read it the same; it stays dark on light in both themes, cameras need that
const kInk = "#16131f";
const kBrand = "#5b4bff";
const kDot = 0.96; // Of a module: a thin gap shows the dots, a wider one made sharp, tilted photos fail to read
const kRound = 0.3; // The corners of a dot, rounder ones lost reads the same way

export function QrCode({ value, size = 240, label }: { value: string; size?: number; label: string }) {
  const qr = encode(value, { ecc: "H", border: 0 });
  const count = qr.size;
  const quiet = 3; // The empty edge readers look for
  const box = count + quiet * 2;

  // The three corner squares are drawn whole, the dots skip them
  const corners = [
    [0, 0],
    [count - 7, 0],
    [0, count - 7],
  ];
  const inCorner = (x: number, y: number) => corners.some(([cx, cy]) => x >= cx && x < cx + 7 && y >= cy && y < cy + 7);

  // A space in the middle for the mark, odd so it sits on whole modules
  const hole = Math.max(5, Math.round(count * 0.22) | 1);
  const holeStart = (count - hole) / 2;
  const inHole = (x: number, y: number) => x >= holeStart && x < holeStart + hole && y >= holeStart && y < holeStart + hole;

  const dots: string[] = [];
  const edge = kDot - kRound * 2;

  for (let y = 0; y < count; y++) {
    for (let x = 0; x < count; x++) {
      if (qr.data[y][x] && !inCorner(x, y) && !inHole(x, y)) {
        const cx = x + quiet + 0.5;
        const cy = y + quiet + 0.5;
        dots.push(`M${cx - kDot / 2 + kRound} ${cy - kDot / 2}h${edge}a${kRound} ${kRound} 0 0 1 ${kRound} ${kRound}v${edge}a${kRound} ${kRound} 0 0 1 ${-kRound} ${kRound}h${-edge}a${kRound} ${kRound} 0 0 1 ${-kRound} ${-kRound}v${-edge}a${kRound} ${kRound} 0 0 1 ${kRound} ${-kRound}z`);
      }
    }
  }

  return (
    <svg className="qr-code" role="img" aria-label={label} width={size} height={size} viewBox={`0 0 ${box} ${box}`} style={{ display: "block", borderRadius: 20 }}>
      <rect width={box} height={box} rx={box * 0.08} fill="#ffffff" />
      <path d={dots.join("")} fill={kInk} />

      {corners.map(([cx, cy]) => (
        <g key={`${cx}-${cy}`} transform={`translate(${cx + quiet} ${cy + quiet})`}>
          <rect x={0.5} y={0.5} width={6} height={6} rx={2} fill="none" stroke={kInk} strokeWidth={1} />
          <rect x={2} y={2} width={3} height={3} rx={1} fill={kBrand} />
        </g>
      ))}

      <g transform={`translate(${holeStart + quiet} ${holeStart + quiet})`}>
        <rect x={0.4} y={0.4} width={hole - 0.8} height={hole - 0.8} rx={hole * 0.28} fill="#ffffff" stroke="#e7e4f4" strokeWidth={0.25} />
        <g transform={`translate(${hole * 0.18} ${hole * 0.18}) scale(${(hole * 0.64) / 24})`}>
          <path d="M4.5 19.5 12 4.5l7.5 15" stroke={kBrand} strokeWidth={4} strokeLinecap="round" strokeLinejoin="round" fill="none" />
        </g>
      </g>
    </svg>
  );
}
