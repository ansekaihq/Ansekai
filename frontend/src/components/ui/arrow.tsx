import styles from "./arrow.module.css";

// The arrow of back links, pagers and next buttons, it takes the color and size of the text
export function Arrow({ to = "left" }: { to?: "left" | "right" }) {
  return (
    <svg className={`${styles.arrow} ${to === "left" ? styles.left : styles.right}`} viewBox="0 0 24 24" aria-hidden="true">
      <path d={to === "left" ? "M19 12H5.5M11 5.5L4.5 12l6.5 6.5" : "M5 12h13.5M13 5.5l6.5 6.5-6.5 6.5"} />
    </svg>
  );
}
