import { Reveal } from "@/components/motion/reveal";
import { regions } from "@/lib/demo-data";

import styles from "./overworld.module.css";

// Steps like the paths on the map of an old adventure, level to level
const route = regions
  .map(({ x, y }, index) => {
    const previous = regions[index - 1];

    return previous ? `H ${x} V ${y}` : `M ${x} ${y}`;
  })
  .join(" ");

export function Overworld() {
  return (
    <div className={styles.world}>
      <Reveal className={styles.map}>
        <svg viewBox="0 0 1000 420" role="img" aria-label="Map of six server regions connected by a path">
          <path className={styles.route} d={route} />

          {regions.map((region) => (
            <g key={region.id} className={styles.node}>
              <rect x={region.x - 16} y={region.y - 16} width="32" height="32" />
              <text x={region.x} y={region.y - 28} textAnchor="middle">
                {region.code}
              </text>
            </g>
          ))}
        </svg>
      </Reveal>

      <ul className={styles.list}>
        {regions.map((region, index) => (
          <li key={region.id}>
            <Reveal delay={index * 70} className={styles.row}>
              <strong>{region.name}</strong>
              <span>{region.ping} ms</span>
              <span>{region.players} online</span>
            </Reveal>
          </li>
        ))}
      </ul>
    </div>
  );
}
