"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { timeAgo } from "@/lib/format";
import type { WorldBody } from "@/lib/world-file";

import styles from "../../game.module.css";
import { bytes, engineLabels, type World } from "../world-list";
import { WorldEditor } from "./world-editor";
import { WorldScene } from "./world-scene";

type Version = { version: number; size: number; bodies: number; triangles: number; source: { engine?: string; version?: string; scene?: string }; createdAt: string };
type Detail = World & { versions: Version[]; templates: { id: string; name: string; liveVersion: number | null }[] };

const shapeNames: [string, string][] = [
  ["box", "Boxes"],
  ["sphere", "Spheres"],
  ["capsule", "Capsules"],
  ["cylinder", "Cylinders"],
  ["convex", "Convex hulls"],
  ["mesh", "Meshes"],
  ["heightfield", "Terrain"],
  ["moving", "Moving objects"],
];

export function WorldViewer({ gameId, worldId }: { gameId: string; worldId: string }) {
  const router = useRouter();
  const [world, setWorld] = useState<Detail | null>(null);
  const [shown, setShown] = useState<number | null>(null);
  const [counts, setCounts] = useState<Record<string, number>>({});
  const [asking, setAsking] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [opened, setOpened] = useState<{ version: number | null; token: number } | null>(null); // The version in the editor of a world of the panel
  const [dirty, setDirty] = useState(false);

  const fetchWorld = useCallback(async () => {
    const response = await fetch(`/api/game/world?id=${gameId}&worldId=${worldId}`);

    if (!response.ok) {
      router.replace(`/dashboard/games/${gameId}/worlds`);
      return null;
    }

    return (await response.json()).world as Detail;
  }, [gameId, worldId, router]);

  useEffect(() => {
    void (async () => {
      const body = await fetchWorld();

      if (body) {
        setWorld(body);
        setShown(body.version > 0 ? body.version : null);
        setOpened({ version: body.version > 0 ? body.version : null, token: 0 });
      }
    })();
  }, [fetchWorld]);

  // A save is the newest version, the editor keeps what it has
  const saved = useCallback(
    async (version: number) => {
      setShown(version);

      const body = await fetchWorld();

      if (body) {
        setWorld(body);
      }
    },
    [fetchWorld],
  );

  const counted = useCallback((bodies: WorldBody[]) => {
    const next: Record<string, number> = {};

    for (const body of bodies) {
      const kind = body.motion ? "moving" : body.shape.type;

      next[kind] = (next[kind] ?? 0) + 1;
    }

    setCounts(next);
  }, []);

  async function remove() {
    const response = await fetch("/api/game/worlds/delete", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, worldId }) });
    const body = await response.json().catch(() => ({}));

    if (!response.ok) {
      setAsking(false);
      setProblem(body.error === "world_in_use" ? `${body.templates.join(", ")} open their rooms with it, give them another world first.` : "The world couldn't be deleted.");
      return;
    }

    router.push(`/dashboard/games/${gameId}/worlds`);
  }

  if (!world || !opened) {
    return null;
  }

  const version = world.versions.find((item) => item.version === shown);
  const source = version?.source;

  const cards = (
    <>
      <section className={styles.sideCard}>
        <h2>Templates</h2>

        {world.templates.length === 0 ? (
          <p className={`${styles.hint} ${styles.worldSource}`}>No template opens its rooms with this world. Pick it in the World card of a template.</p>
        ) : (
          <ul className={styles.versions} aria-label="Templates">
            {world.templates.map((template) => (
              <li key={template.id}>
                <Link href={`/dashboard/games/${gameId}/rooms/${template.id}`} data-iris="off">
                  <b>{template.name}</b>
                </Link>
                <small>{template.liveVersion === null ? "not published with it" : `rooms open with v${template.liveVersion}`}</small>
                {template.liveVersion !== null && template.liveVersion < world.version && <span className={`${styles.accessTag} ${styles.accessServer}`}>Behind</span>}
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className={styles.sideCard}>
        <h2>Versions</h2>

        {world.versions.length === 0 ? (
          <p className={`${styles.hint} ${styles.worldSource}`}>{world.locked ? "Every export is kept here." : "Every save is kept here."}</p>
        ) : (
          <ul className={styles.versions} aria-label="Versions">
            {world.versions.map((item) => (
              <li key={item.version}>
                <b>v{item.version}</b>
                <small>{timeAgo(item.createdAt)}</small>

                {item.version === shown ? (
                  <span className={`${styles.accessTag} ${styles.accessPublic}`}>{world.locked ? "Shown" : "Open"}</span>
                ) : world.locked ? (
                  <button type="button" onClick={() => setShown(item.version)}>
                    Show
                  </button>
                ) : (
                  // An older version opens in the editor, saved it is the newest again
                  <button
                    type="button"
                    disabled={dirty}
                    title={dirty ? "Save or undo the changes first" : undefined}
                    onClick={() => {
                      setShown(item.version);
                      setOpened({ version: item.version, token: opened.token + 1 });
                    }}
                  >
                    Open
                  </button>
                )}
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className={styles.sideCard}>
        {problem && <p className={styles.error}>{problem}</p>}

        <div className={styles.sideActions}>
          <button className={styles.dangerButton} type="button" onClick={() => setAsking(true)}>
            Delete
          </button>

          {asking && (
            <ConfirmDialog
              title="Delete this world?"
              subject={world.name}
              text="Every version is gone for good. A template that opens its rooms with it has to get another world first."
              action="Delete"
              onClose={() => setAsking(false)}
              onConfirm={remove}
            />
          )}
        </div>
      </section>
    </>
  );

  if (!world.locked) {
    return (
      <WorldEditor gameId={gameId} worldId={worldId} name={world.name} version={world.version} opened={opened} onSaved={saved} onDirty={setDirty}>
        {cards}
      </WorldEditor>
    );
  }

  return (
    <div className={styles.ideScreen}>
      <section className={`${styles.console} ${styles.ideEditor}`} aria-label="World">
        <div className={styles.consoleBar}>
          <Link className={styles.ideBack} href={`/dashboard/games/${gameId}/worlds`} data-iris="off">
            <Arrow />
            Worlds
          </Link>

          <span className={styles.ideTitle}>
            <i className={world.version > 0 ? styles.ideLive : ""} aria-hidden="true" />
            {world.name}
            <small>{world.locked ? `From ${engineLabels[world.engine]}, it changes with its next export` : "Made here"}</small>
          </span>
        </div>

        {shown !== null ? (
          <WorldScene key={shown} url={`/api/game/world/file?id=${gameId}&worldId=${worldId}&version=${shown}`} onBodies={counted} />
        ) : (
          <p className={styles.worldEmpty}>This world has no shapes yet.</p>
        )}
      </section>

      <aside className={styles.ideSide} aria-label="World details" data-lenis-prevent>
        <section className={styles.sideCard}>
          <div className={styles.cardHead}>
            <h2>World</h2>
            <span className={styles.loopState}>
              <i aria-hidden="true" />
              {world.locked ? "Locked" : "Editable"}
            </span>
          </div>

          <dl className={styles.loopStats}>
            <div>
              <dt>Bodies</dt>
              <dd>{version?.bodies ?? 0}</dd>
            </div>
            <div>
              <dt>Triangles</dt>
              <dd>{(version?.triangles ?? 0).toLocaleString()}</dd>
            </div>
            <div>
              <dt>Size</dt>
              <dd>{version ? bytes(version.size) : "–"}</dd>
            </div>
          </dl>

          {source?.scene && (
            <p className={`${styles.hint} ${styles.worldSource}`}>
              {source.scene} of {engineLabels[(source.engine as World["engine"]) ?? "unity"] ?? source.engine}
              {source.version ? ` ${source.version}` : ""}
            </p>
          )}

          <ul className={styles.worldLegend} aria-label="Shapes">
            {shapeNames
              .filter(([type]) => counts[type])
              .map(([type, label]) => (
                <li key={type}>
                  {label}
                  <b>{counts[type]}</b>
                </li>
              ))}
          </ul>
        </section>

        {cards}
      </aside>
    </div>
  );
}
