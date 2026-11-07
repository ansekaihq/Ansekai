import styles from "./backdrop.module.css";

// Soft lights behind the glass, blur has nothing to show without them
export function Backdrop() {
  return (
    <div className={styles.backdrop} aria-hidden="true">
      <span className={`${styles.light} ${styles.violet}`} />
      <span className={`${styles.light} ${styles.rose}`} />
      <span className={`${styles.light} ${styles.blue}`} />
      <span className={`${styles.light} ${styles.amber}`} />
      <span className={styles.grain} />
    </div>
  );
}
