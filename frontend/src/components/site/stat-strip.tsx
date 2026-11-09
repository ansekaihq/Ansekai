import styles from "./stat-strip.module.css";

export function StatStrip({ items }: { items: { value: string; label: string }[] }) {
  return (
    <dl className={styles.strip}>
      {items.map((stat) => (
        <div key={stat.label}>
          <dd>{stat.value}</dd>
          <dt>{stat.label}</dt>
        </div>
      ))}
    </dl>
  );
}
