"use client";

import { useEffect, useState } from "react";

import type { RealtimeAccess } from "@/lib/auth";

import styles from "../game.module.css";
import { ValueEditor, type Editing } from "../value-editor";

type Node = { value: unknown; version: number; access: RealtimeAccess };

type Child = {
  name: string;
  path: string;
  paths: number; // Values at and under this name
  node: Node | null;
};

type Level = { path: string; children: Child[]; node: Node | null };

const accessStyle: Record<RealtimeAccess, string> = {
  public: `${styles.accessTag} ${styles.accessPublic}`,
  players: styles.accessTag,
  shared: styles.accessTag,
  server: `${styles.accessTag} ${styles.accessServer}`,
};

// Only the level on the screen is loaded, a big game stays light here
export function RealtimeBrowser({ gameId }: { gameId: string }) {
  const [path, setPath] = useState("");
  const [loaded, setLoaded] = useState<Level | null>(null);
  const [failed, setFailed] = useState(false);
  const [editing, setEditing] = useState<Editing | null>(null);
  const [version, setVersion] = useState(0);

  const level = loaded?.path === path ? loaded : null;
  const children = level?.children ?? null;
  const parts = path ? path.split("/") : [];

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/realtime?${new URLSearchParams({ id: gameId, path })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setLoaded({ path, ...((await response.json()) as Omit<Level, "path">) });
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, path, version]);

  function open(child: Child) {
    // A name with values under it opens, its own value is the first row of that level
    if (child.node && child.paths === 1) {
      setEditing({ name: child.path, value: child.node.value, version: child.node.version });
    } else {
      setPath(child.path);
    }
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <nav className={styles.crumbs} aria-label="Path">
          <button type="button" aria-current={parts.length === 0 ? "location" : undefined} onClick={() => setPath("")}>
            root
          </button>

          {parts.map((part, index) => (
            <span key={index}>
              /
              <button type="button" aria-current={index === parts.length - 1 ? "location" : undefined} onClick={() => setPath(parts.slice(0, index + 1).join("/"))}>
                {part}
              </button>
            </span>
          ))}
        </nav>

        <button className={styles.addRule} type="button" onClick={() => setEditing({ start: path ? `${path}/` : "" })}>
          + Add value
        </button>
      </div>

      {level?.node && (
        <ul className={styles.playerPick} aria-label="Value of this path">
          <li>
            <button className={styles.dataRow} type="button" onClick={() => setEditing({ name: path, value: level.node?.value, version: level.node?.version ?? 0 })}>
              <code>this path</code>
              <code>{JSON.stringify(level.node.value)}</code>
              <span className={accessStyle[level.node.access]}>{level.node.access}</span>
            </button>
          </li>
        </ul>
      )}

      {children?.length === 0 && !level?.node && <p className={styles.none}>{path ? "Nothing is left here." : "Nothing here yet. Add a value like config/version."}</p>}

      {children && children.length > 0 && (
        <ul className={styles.playerPick} aria-label="Values">
          {children.map((child) => (
            <li key={child.path}>
              <button className={styles.dataRow} type="button" onClick={() => open(child)}>
                <code>{child.name}</code>

                {child.node && child.paths === 1 ? <code>{JSON.stringify(child.node.value)}</code> : <code className={styles.folderMark}>{child.paths} values →</code>}

                {child.node && child.paths === 1 ? <span className={accessStyle[child.node.access]}>{child.node.access}</span> : <span />}
              </button>
            </li>
          ))}
        </ul>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t load that. Try again.</p>}

      {editing && (
        <ValueEditor
          endpoint="/api/game/realtime"
          target={{ gameId }}
          field="path"
          placeholder="config/version"
          editing={editing}
          onClose={() => setEditing(null)}
          onChanged={() => setVersion(version + 1)}
        />
      )}
    </section>
  );
}
