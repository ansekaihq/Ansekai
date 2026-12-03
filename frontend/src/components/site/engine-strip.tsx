import styles from "./engine-strip.module.css";

type Engine = { name: string; status: string; state: string };

// Under the hero: the engines a game can use, each opens the part of the page that tells more
export function EngineStrip({ label, engines }: { label: string; engines: Engine[] }) {
  return (
    <nav className={styles.strip} aria-label={label}>
      <span className={styles.label}>{label}</span>

      <ul>
        {engines.map((engine) => (
          <li key={engine.name}>
            <a href="#engines" data-status={engine.status}>
              <b>{engine.name}</b>
              <span>
                <i aria-hidden="true" />
                {engine.state}
              </span>
            </a>
          </li>
        ))}
      </ul>
    </nav>
  );
}
