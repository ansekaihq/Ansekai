"use client";

import { useCallback, useEffect, useRef, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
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

type Inline = { path: string; text: string; version: number; bad: boolean };

const refreshMs = 10000;
const maxChildren = 200; // The server gives this many at once
const maxExpanded = 100; // Expand all stops here, a big game has no end
const root = "";

const accessStyle: Record<RealtimeAccess, string> = {
  public: `${styles.accessTag} ${styles.accessPublic}`,
  players: styles.accessTag,
  shared: styles.accessTag,
  server: `${styles.accessTag} ${styles.accessServer}`,
};

function valueTone(value: unknown) {
  switch (typeof value) {
    case "string":
      return styles.valueText;
    case "number":
      return styles.valueNumber;
    case "boolean":
      return styles.valueBoolean;
    default:
      return value === null ? styles.valueNull : styles.valueObject;
  }
}

function hasFolder(child: Child) {
  return child.paths > (child.node ? 1 : 0);
}

function isSimple(value: unknown) {
  return value === null || typeof value !== "object";
}

export function RealtimeBrowser({ gameId }: { gameId: string }) {
  const [levels, setLevels] = useState<Record<string, Child[]>>({});
  const [open, setOpen] = useState<Set<string>>(new Set());
  const [failed, setFailed] = useState(false);
  const [editing, setEditing] = useState<Editing | null>(null);
  const [inline, setInline] = useState<Inline | null>(null);
  const [asking, setAsking] = useState<Child | null>(null); // A delete asks first, a branch takes everything under it
  const [problem, setProblem] = useState<{ path: string; text: string } | null>(null);
  const [goal, setGoal] = useState("");
  const [busy, setBusy] = useState(false);
  const openRef = useRef(open);

  useEffect(() => {
    openRef.current = open;
  }, [open]);

  const readLevel = useCallback(
    async (path: string) => {
      const response = await fetch(`/api/game/realtime?${new URLSearchParams({ id: gameId, path })}`);

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      return ((await response.json()) as { children: Child[] }).children;
    },
    [gameId],
  );

  // Every open level again, what a game or another tab changed shows up by itself
  const refresh = useCallback(async () => {
    try {
      const paths = [root, ...openRef.current];
      const read = await Promise.all(paths.map((path) => readLevel(path).catch(() => [])));

      setLevels(Object.fromEntries(paths.map((path, index) => [path, read[index] ?? []])));
      setFailed(false);
    } catch {
      setFailed(true);
    }
  }, [readLevel]);

  useEffect(() => {
    const first = window.setTimeout(() => void refresh(), 0);
    const timer = window.setInterval(() => void refresh(), refreshMs);

    return () => {
      window.clearTimeout(first);
      window.clearInterval(timer);
    };
  }, [refresh]);

  async function toggle(path: string) {
    const next = new Set(open);

    if (next.has(path)) {
      // The levels under it close too, so opening it again is calm
      for (const item of next) {
        if (item === path || item.startsWith(`${path}/`)) {
          next.delete(item);
        }
      }

      setOpen(next);
      return;
    }

    next.add(path);
    setOpen(next);

    if (!levels[path]) {
      const children = await readLevel(path);

      setLevels((current) => ({ ...current, [path]: children }));
    }
  }

  async function expandAll() {
    setBusy(true);

    const found: Record<string, Child[]> = { ...levels };
    const queue = [root];
    const next = new Set<string>();

    while (queue.length > 0 && next.size < maxExpanded) {
      const path = queue.shift() ?? root;
      const children = found[path] ?? (await readLevel(path));

      found[path] = children;

      if (path !== root) {
        next.add(path);
      }

      queue.push(...children.filter(hasFolder).map((child) => child.path));
    }

    setLevels(found);
    setOpen(next);
    setBusy(false);
  }

  async function goTo(event: FormEvent) {
    event.preventDefault();

    const parts = goal.trim().replace(/^\/+|\/+$/g, "").split("/").filter(Boolean);
    const next = new Set(open);
    const found = { ...levels };

    for (let size = 1; size <= parts.length; size++) {
      const path = parts.slice(0, size).join("/");

      found[path] = found[path] ?? (await readLevel(path));

      if (found[path].length > 0) {
        next.add(path);
      }
    }

    setLevels(found);
    setOpen(next);
  }

  async function saveInline() {
    if (!inline) {
      return;
    }

    let value: unknown;

    try {
      value = JSON.parse(inline.text);
    } catch {
      setInline({ ...inline, bad: true });
      setProblem({ path: inline.path, text: 'This isn\'t valid JSON, text needs "quotes".' });
      return;
    }

    const response = await fetch("/api/game/realtime/set", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, path: inline.path, value, version: inline.version }),
    });

    if (response.ok) {
      setInline(null);
      setProblem(null);
      await refresh();
      return;
    }

    const answer = (await response.json().catch(() => null)) as { error?: string } | null;

    setProblem({
      path: inline.path,
      text: answer?.error === "version_conflict" ? "Something else changed this, press Esc and try again." : answer?.error === "storage_full" ? "Your plan has no room left for this." : "Couldn't save that.",
    });
  }

  async function remove(child: Child) {
    setBusy(true);

    if (hasFolder(child)) {
      // The server takes a big folder in parts
      for (let more = true; more; ) {
        const response = await fetch("/api/game/realtime/delete-tree", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, path: child.path }),
        });

        more = response.ok && ((await response.json()) as { more: boolean }).more;
      }
    } else {
      await fetch("/api/game/realtime/delete", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, path: child.path }),
      });
    }

    setBusy(false);
    await refresh();
  }

  function startEdit(child: Child) {
    if (!child.node) {
      return;
    }

    setProblem(null);

    // A list or an object doesn't fit in a line
    if (isSimple(child.node.value)) {
      setInline({ path: child.path, text: JSON.stringify(child.node.value), version: child.node.version, bad: false });
    } else {
      setEditing({ name: child.path, value: child.node.value, version: child.node.version });
    }
  }

  function renderLevel(path: string) {
    const children = levels[path];

    if (!children) {
      return null;
    }

    return (
      <>
        {children.map((child) => {
          const folder = hasFolder(child);
          const expanded = open.has(child.path);
          const editingHere = inline?.path === child.path;

          return (
            <li key={child.path}>
              <div className={styles.treeRow}>
                {folder ? (
                  <button className={styles.treeToggle} type="button" aria-expanded={expanded} aria-label={`${expanded ? "Close" : "Open"} ${child.path}`} onClick={() => void toggle(child.path)}>
                    <svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" strokeWidth="3" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                      <path d="m9 6 6 6-6 6" />
                    </svg>
                  </button>
                ) : (
                  <span className={styles.treeSpacer} />
                )}

                {folder ? (
                  <button className={styles.treeName} type="button" tabIndex={-1} onClick={() => void toggle(child.path)}>
                    {child.name}
                  </button>
                ) : (
                  <span className={styles.treeName}>{child.name}</span>
                )}

                {child.node && !editingHere && (
                  <button className={`${styles.treeValue} ${valueTone(child.node.value)}`} type="button" aria-label={`Edit ${child.path}`} onClick={() => startEdit(child)}>
                    {JSON.stringify(child.node.value)}
                  </button>
                )}

                {editingHere && (
                  <input
                    className={`${styles.treeEdit} ${inline.bad ? styles.treeEditBad : ""}`}
                    aria-label={`Value of ${child.path}`}
                    spellCheck={false}
                    autoFocus
                    value={inline.text}
                    onChange={(event) => {
                      setInline({ ...inline, text: event.target.value, bad: false });
                      setProblem(null);
                    }}
                    onKeyDown={(event) => {
                      if (event.key === "Enter") {
                        void saveInline();
                      }

                      if (event.key === "Escape") {
                        setInline(null);
                        setProblem(null);
                      }
                    }}
                    onBlur={() => {
                      if (!problem) {
                        setInline(null);
                      }
                    }}
                  />
                )}

                {folder && !expanded && <span className={styles.treeCount}>{child.paths} values</span>}

                {child.node && !editingHere && <span className={accessStyle[child.node.access]}>{child.node.access}</span>}

                <span className={styles.treeActions}>
                  <button type="button" aria-label={`Add under ${child.path}`} title="Add under this" onClick={() => setEditing({ start: `${child.path}/` })}>
                    +
                  </button>
                  <button type="button" aria-label={`Delete ${child.path}`} title="Delete" disabled={busy} onClick={() => setAsking(child)}>
                    ×
                  </button>
                </span>
              </div>

              {problem?.path === child.path && <p className={styles.treeProblem}>{problem.text}</p>}

              {folder && expanded && <ul>{renderLevel(child.path)}</ul>}
            </li>
          );
        })}

        {children.length >= maxChildren && <li className={styles.treeMore}>Only the first {maxChildren} are shown here.</li>}
      </>
    );
  }

  const first = levels[root];

  return (
    <section className={styles.card}>
      <div className={styles.treeTools}>
        <form className={styles.searchBox} onSubmit={goTo}>
          <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
            <circle cx="11" cy="11" r="7" />
            <path d="m20 20-3.5-3.5" />
          </svg>
          <input aria-label="Go to a path" placeholder="Go to a path, like config/version" spellCheck={false} value={goal} onChange={(event) => setGoal(event.target.value)} />
        </form>

        <button className={styles.quietButton} type="button" disabled={busy} onClick={() => void expandAll()}>
          Expand all
        </button>
        <button className={styles.quietButton} type="button" onClick={() => setOpen(new Set())}>
          Collapse
        </button>
        <button className={styles.addRule} type="button" onClick={() => setEditing({ start: "" })}>
          + Add value
        </button>
      </div>

      {first?.length === 0 && <p className={styles.none}>Nothing here yet. Add a value like config/version.</p>}

      {first && first.length > 0 && (
        <ul className={styles.tree} aria-label="Values">
          {renderLevel(root)}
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
          onChanged={() => {
            const parts = "start" in editing ? editing.start.split("/").filter(Boolean) : [];

            // A value added under a line opens that line, so the new value is in sight
            if (parts.length > 0) {
              setOpen((current) => {
                const next = new Set(current);

                parts.forEach((_, index) => next.add(parts.slice(0, index + 1).join("/")));
                openRef.current = next;

                return next;
              });
            }

            window.setTimeout(() => void refresh(), 0);
          }}
        />
      )}

      {asking && (
        <ConfirmDialog
          title={hasFolder(asking) ? "Delete this branch?" : "Delete this value?"}
          subject={asking.path}
          text={
            hasFolder(asking)
              ? `${asking.paths.toLocaleString("en-US")} ${asking.paths === 1 ? "value" : "values"} at and under it go, every listener hears it and they can't come back.`
              : "Every listener hears it at once, a deleted value can't come back."
          }
          action="Delete"
          onClose={() => setAsking(null)}
          onConfirm={() => {
            const child = asking;

            setAsking(null);
            void remove(child);
          }}
        />
      )}
    </section>
  );
}
