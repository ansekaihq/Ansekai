import styles from "./stories.module.css";

export function Stories({ items }: { items: { quote: string; name: string; role: string; studio: string }[] }) {
  return (
    <ul className={styles.stories}>
      {items.map((story, index) => (
        <li key={index}>
          <blockquote>{story.quote}</blockquote>
          <footer>
            <i aria-hidden="true">{story.name.slice(0, 1)}</i>
            <span>
              <b>{story.name}</b>
              <small>
                {story.role}, {story.studio}
              </small>
            </span>
          </footer>
        </li>
      ))}
    </ul>
  );
}
