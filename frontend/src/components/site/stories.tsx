import { stories } from "@/lib/site-data";

import styles from "./stories.module.css";

export function Stories() {
  return (
    <ul className={styles.stories}>
      {stories.map((story) => (
        <li key={story.name}>
          <blockquote>{story.quote}</blockquote>
          <footer>
            <i aria-hidden="true">{story.name[0]}</i>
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
