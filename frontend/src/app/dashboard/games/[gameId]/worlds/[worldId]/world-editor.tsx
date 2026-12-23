"use client";

import Link from "next/link";
import { useCallback, useEffect, useRef, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Segmented } from "@/components/ui/segmented";
import { readWorld, writeWorld } from "@/lib/world-file";

import styles from "../../game.module.css";
import { EditorScene, type Mode, type SceneApi } from "./editor-scene";
import { fromBody, keyPattern, maxObjects, type Motion, newKey, nextName, presets, type Shape, toBody, type Vec } from "./shapes";

type Props = {
  gameId: string;
  worldId: string;
  name: string;
  version: number; // The newest version, the next save is the one after it
  opened: { version: number | null; token: number }; // The version the editor starts from, a new token opens it again
  onSaved: (version: number) => void | Promise<void>;
  onDirty: (dirty: boolean) => void;
  children: React.ReactNode; // The cards under those of the editor
};

const modes: { id: Mode; label: string; key: string }[] = [
  { id: "translate", label: "Move", key: "W" },
  { id: "rotate", label: "Turn", key: "E" },
  { id: "scale", label: "Size", key: "R" },
];

const motions: { id: Motion; label: string }[] = [
  { id: "still", label: "Still" },
  { id: "dynamic", label: "Dynamic" },
  { id: "kinematic", label: "Kinematic" },
];

const motionHints: Record<Motion, string> = {
  still: "A wall of the level, a player can't walk through it.",
  dynamic: "It falls and gets pushed in every room, a player that touches it holds it for a while.",
  kinematic: "Only the code of the room moves it, like a door or a lift.",
};

const saveErrors: Record<string, string> = {
  worlds_full: "The worlds of this game hold 512 MB at most.",
  world_locked: "This world comes from an export now, it can't be saved here.",
  world_not_found: "The world is gone.",
  rate_limited: "This world was saved very often, wait a few minutes.",
  disk_full: "The server has no room on its disk now.",
  game_locked: "The plan has no room for this game, nothing new goes into it.",
};

// A number typed in a field counts once the field is left or Enter is pressed, a wrong one goes back
function NumberField({ label, value, min, onCommit }: { label: string; value: number; min?: number; onCommit: (value: number) => void }) {
  const [text, setText] = useState(String(value)); // Its key has the value, a new value starts it again

  const commit = () => {
    const number = Number(text);

    if (text.trim() === "" || !Number.isFinite(number) || (min !== undefined && number < min)) {
      setText(String(value));
    } else if (number !== value) {
      onCommit(Math.round(number * 1000) / 1000);
    }
  };

  return (
    <label className={styles.worldNumber}>
      <b data-axis={label}>{label}</b>
      <input
        inputMode="decimal"
        value={text}
        aria-label={label}
        onChange={(event) => setText(event.target.value)}
        onBlur={commit}
        onKeyDown={(event) => event.key === "Enter" && (event.target as HTMLInputElement).blur()}
      />
    </label>
  );
}

function Triple({ label, value, min, onCommit }: { label: string; value: Vec; min?: number; onCommit: (value: Vec) => void }) {
  return (
    <div className={styles.worldField}>
      <span>{label}</span>
      <div className={styles.worldTriple}>
        {(["X", "Y", "Z"] as const).map((axis, index) => (
          <NumberField key={`${axis}${value[index]}`} label={axis} value={value[index]!} min={min} onCommit={(number) => onCommit(value.map((item, at) => (at === index ? number : item)) as Vec)} />
        ))}
      </div>
    </div>
  );
}

function base64(bytes: Uint8Array) {
  let text = "";

  for (let index = 0; index < bytes.length; index += 0x8000) {
    text += String.fromCharCode(...bytes.subarray(index, index + 0x8000));
  }

  return btoa(text);
}

// The editor of a world made in the panel: shapes from the bar, moved with the gizmo or typed in, saved as the next version of the world
export function WorldEditor({ gameId, worldId, name, version, opened, onSaved, onDirty, children }: Props) {
  const [shapes, setShapes] = useState<Shape[]>([]);
  const [selected, setSelected] = useState<number | null>(null);
  const [mode, setMode] = useState<Mode>("translate");
  const [snapMove, setSnapMove] = useState(true);
  const [snapTurn, setSnapTurn] = useState(true);
  const [view, setView] = useState<"perspective" | "top">("perspective");
  const [loadedFor, setLoadedFor] = useState<number | null>(null); // The token of the version the shapes come from
  const [dirty, setDirty] = useState(false);
  const [saving, setSaving] = useState(false);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const api = useRef<SceneApi | null>(null);
  const onApi = useCallback((given: SceneApi | null) => {
    api.current = given;
  }, []);
  const history = useRef<{ steps: Shape[][]; at: number }>({ steps: [[]], at: 0 });
  const ids = useRef(1);

  useEffect(() => onDirty(dirty), [dirty, onDirty]);

  // The version opened is where the history starts
  useEffect(() => {
    let stopped = false;

    void (async () => {
      let start: Shape[] = [];

      if (opened.version !== null) {
        const response = await fetch(`/api/game/world/file?id=${gameId}&worldId=${worldId}&version=${opened.version}`);

        if (!response.ok) {
          setProblem("The file of this version couldn't be read.");
          return;
        }

        start = readWorld(await response.arrayBuffer()).flatMap((body) => fromBody(body, ids.current++) ?? []);
      }

      if (!stopped) {
        history.current = { steps: [start], at: 0 };
        setShapes(start);
        setSelected(null);
        setDirty(false);
        setProblem(null);
        setLoadedFor(opened.token);
      }
    })();

    return () => {
      stopped = true;
    };
  }, [gameId, worldId, opened.version, opened.token]);

  // Every change is a step of the history, a step back and a new change drops the steps after it
  const commit = useCallback((next: Shape[]) => {
    const kept = history.current.steps.slice(0, history.current.at + 1);

    kept.push(next);
    history.current = { steps: kept.slice(-200), at: Math.min(kept.length, 200) - 1 };
    setShapes(next);
    setDirty(true);
    setNotice(null);
  }, []);

  const travel = useCallback((by: number) => {
    const at = history.current.at + by;

    if (at < 0 || at >= history.current.steps.length) {
      return;
    }

    const step = history.current.steps[at]!;

    history.current.at = at;
    setShapes(step);
    setSelected((current) => (step.some((shape) => shape.id === current) ? current : null));
    setDirty(true);
  }, []);

  const change = useCallback((id: number, patch: Partial<Shape>) => commit(shapes.map((shape) => (shape.id === id ? { ...shape, ...patch } : shape))), [commit, shapes]);

  function add(preset: (typeof presets)[number]) {
    const shape = { ...preset.make(api.current?.target() ?? [0, 0, 0]), id: ids.current++, name: nextName(shapes, preset.id) };

    commit([...shapes, shape]);
    setSelected(shape.id);
  }

  const remove = useCallback(() => {
    if (selected !== null) {
      commit(shapes.filter((shape) => shape.id !== selected));
      setSelected(null);
    }
  }, [commit, selected, shapes]);

  const duplicate = useCallback(() => {
    const source = shapes.find((shape) => shape.id === selected);

    if (!source || (source.motion !== "still" && shapes.filter((shape) => shape.motion !== "still").length >= maxObjects)) {
      return;
    }

    const copy: Shape = {
      ...source,
      id: ids.current++,
      name: nextName(shapes, source.name.replace(/ \d+$/, "")),
      position: [source.position[0] + 1, source.position[1], source.position[2]],
      key: source.motion === "still" ? "" : newKey(),
    };

    commit([...shapes, copy]);
    setSelected(copy.id);
  }, [commit, selected, shapes]);

  const save = useCallback(async () => {
    if (saving) {
      return;
    }

    setSaving(true);
    setProblem(null);

    const response = await fetch("/api/game/worlds/save", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, worldId, file: base64(writeWorld(shapes.map(toBody))) }),
    });
    const body = await response.json().catch(() => ({}));

    setSaving(false);

    if (!response.ok) {
      setProblem(body.error === "invalid_world" ? `The server didn't take it: ${body.message}.` : (saveErrors[body.error] ?? "The world couldn't be saved."));
      return;
    }

    setDirty(false);
    setNotice(body.unchanged ? "Nothing changed" : `Saved as v${body.version}`);
    void onSaved(body.version);
  }, [gameId, worldId, onSaved, saving, shapes]);

  // W, E and R pick the tool like in an engine, Delete removes, the usual keys undo, redo, duplicate and save
  useEffect(() => {
    const press = (event: KeyboardEvent) => {
      const typing = event.target instanceof HTMLInputElement || event.target instanceof HTMLTextAreaElement;
      const command = event.ctrlKey || event.metaKey;
      const key = event.key.toLowerCase();

      if (command && key === "s") {
        event.preventDefault();
        void save();
      } else if (typing) {
        return;
      } else if (command && key === "z") {
        event.preventDefault();
        travel(event.shiftKey ? 1 : -1);
      } else if (command && key === "y") {
        event.preventDefault();
        travel(1);
      } else if (command && key === "d") {
        event.preventDefault();
        duplicate();
      } else if (!command && (key === "delete" || key === "backspace")) {
        remove();
      } else if (!command) {
        const picked = modes.find((item) => item.key.toLowerCase() === key);

        if (picked) {
          setMode(picked.id);
        }
      }
    };

    window.addEventListener("keydown", press);

    return () => window.removeEventListener("keydown", press);
  }, [duplicate, remove, save, travel]);

  // Leaving with changes that aren't saved asks first
  useEffect(() => {
    if (!dirty) {
      return;
    }

    const leave = (event: BeforeUnloadEvent) => event.preventDefault();

    window.addEventListener("beforeunload", leave);

    return () => window.removeEventListener("beforeunload", leave);
  }, [dirty]);

  const loaded = loadedFor === opened.token;
  const shape = shapes.find((item) => item.id === selected);
  const moving = shapes.filter((item) => item.motion !== "still").length;

  function setMotion(motion: Motion) {
    if (!shape || motion === shape.motion) {
      return;
    }

    if (shape.motion === "still" && moving >= maxObjects) {
      setProblem(`A world has ${maxObjects} shapes that move at most.`);
      return;
    }

    change(shape.id, { motion, key: shape.key || newKey() });
  }

  function setKey(key: string) {
    if (!shape) {
      return;
    }

    if (!keyPattern.test(key)) {
      setProblem("A key is 1 to 64 letters, digits, - and _.");
    } else if (shapes.some((item) => item.id !== shape.id && item.motion !== "still" && item.key === key)) {
      setProblem(`Another shape has the key ${key}.`);
    } else {
      setProblem(null);
      change(shape.id, { key });
    }
  }

  return (
    <div className={styles.ideScreen}>
      <section className={`${styles.console} ${styles.ideEditor}`} aria-label="World editor">
        <div className={styles.consoleBar}>
          <Link className={styles.ideBack} href={`/dashboard/games/${gameId}/worlds`} data-iris="off">
            <Arrow />
            Worlds
          </Link>

          <span className={styles.ideTitle}>
            <i className={version > 0 ? styles.ideLive : ""} aria-hidden="true" />
            {name}
            <small role="status">{dirty ? "Not saved yet" : (notice ?? (version > 0 ? `Made here · v${version}` : "Made here"))}</small>
          </span>

          <button type="button" aria-label="Undo" title="Undo" onClick={() => travel(-1)}>
            <svg className={styles.worldIcon} viewBox="0 0 24 24" aria-hidden="true">
              <path d="M9 14 4 9l5-5" />
              <path d="M4 9h10a6 6 0 0 1 0 12h-3" />
            </svg>
          </button>
          <button type="button" aria-label="Redo" title="Redo" onClick={() => travel(1)}>
            <svg className={styles.worldIcon} viewBox="0 0 24 24" aria-hidden="true">
              <path d="m15 14 5-5-5-5" />
              <path d="M20 9H10a6 6 0 0 0 0 12h3" />
            </svg>
          </button>
          <button className={styles.ideRun} type="button" disabled={saving || !loaded || !dirty} onClick={() => void save()}>
            Save as v{version + 1}
          </button>
        </div>

        <div className={styles.worldTools}>
          <div className={styles.worldGroup} aria-label="Add a shape">
            {presets.map((preset, index) => (
              <button key={preset.id} type="button" disabled={!loaded} onClick={() => add(preset)}>
                {index === 0 && (
                  <svg className={styles.worldIcon} viewBox="0 0 24 24" aria-hidden="true">
                    <path d="M12 5v14M5 12h14" />
                  </svg>
                )}
                {preset.label}
              </button>
            ))}
          </div>

          <div className={styles.worldGroup} aria-label="Tool">
            {modes.map((item) => (
              <button key={item.id} type="button" aria-pressed={mode === item.id} onClick={() => setMode(item.id)}>
                {item.label} <kbd>{item.key}</kbd>
              </button>
            ))}
          </div>

          <div className={styles.worldGroup} aria-label="Snap">
            <button type="button" aria-pressed={snapMove} onClick={() => setSnapMove(!snapMove)}>
              Snap 0.5 m
            </button>
            <button type="button" aria-pressed={snapTurn} onClick={() => setSnapTurn(!snapTurn)}>
              15°
            </button>
          </div>

          <div className={`${styles.worldGroup} ${styles.worldView}`} aria-label="View">
            {(["perspective", "top"] as const).map((item) => (
              <button
                key={item}
                type="button"
                aria-pressed={view === item}
                onClick={() => {
                  setView(item);
                  api.current?.look(item);
                }}
              >
                {item === "top" ? "Top" : "Perspective"}
              </button>
            ))}
          </div>
        </div>

        {loaded && (
          <EditorScene
            key={opened.token}
            shapes={shapes}
            selected={selected}
            mode={mode}
            snapMove={snapMove}
            snapTurn={snapTurn}
            onApi={onApi}
            onPick={setSelected}
            onMoved={change}
          />
        )}

        {loaded && shapes.length === 0 && <p className={styles.worldHud}>Add a floor and walls from the bar, a drag turns around and a click picks a shape.</p>}
      </section>

      <aside className={styles.ideSide} aria-label="World details" data-lenis-prevent>
        {problem && (
          <section className={styles.sideCard}>
            <p className={styles.error}>{problem}</p>
          </section>
        )}

        {shape ? (
          <section className={styles.sideCard} aria-label="Picked shape">
            <div className={styles.cardHead}>
              <h2>{shape.name}</h2>
              <span className={styles.loopState}>{shape.kind[0]!.toUpperCase() + shape.kind.slice(1)}</span>
            </div>

            <label className={styles.worldField}>
              <span>Name</span>
              <input
                key={shape.id}
                className={styles.worldText}
                defaultValue={shape.name}
                maxLength={128}
                onBlur={(event) => event.target.value.trim() && event.target.value !== shape.name && change(shape.id, { name: event.target.value.trim() })}
                onKeyDown={(event) => event.key === "Enter" && (event.target as HTMLInputElement).blur()}
              />
            </label>

            <Triple label="Position (m)" value={shape.position} onCommit={(position) => change(shape.id, { position })} />
            <Triple label="Rotation (°)" value={shape.turn} onCommit={(turn) => change(shape.id, { turn })} />

            {shape.kind === "box" ? (
              <Triple label="Size (m)" value={shape.size} min={0.01} onCommit={(size) => change(shape.id, { size })} />
            ) : (
              <div className={styles.worldField}>
                <span>{shape.kind === "sphere" ? "Radius (m)" : "Radius and height (m)"}</span>
                <div className={styles.worldTriple}>
                  <NumberField key={`r${shape.id}-${shape.radius}`} label="R" value={shape.radius} min={0.01} onCommit={(radius) => change(shape.id, { radius })} />
                  {shape.kind !== "sphere" && <NumberField key={`h${shape.id}-${shape.height}`} label="H" value={shape.height} min={0.02} onCommit={(height) => change(shape.id, { height })} />}
                </div>
              </div>
            )}

            <div className={styles.worldField}>
              <span>Motion</span>
              <Segmented label="Motion" value={shape.motion} options={motions} onChange={setMotion} />
            </div>

            {shape.motion !== "still" && (
              <div className={styles.worldPair}>
                <label className={styles.worldField}>
                  <span>Key</span>
                  <input
                    key={`${shape.id}-${shape.key}`}
                    className={`${styles.worldText} ${styles.worldKey}`}
                    defaultValue={shape.key}
                    maxLength={64}
                    onBlur={(event) => event.target.value !== shape.key && setKey(event.target.value)}
                    onKeyDown={(event) => event.key === "Enter" && (event.target as HTMLInputElement).blur()}
                  />
                </label>
                {shape.motion === "dynamic" && (
                  <div className={styles.worldField}>
                    <span>Mass (kg)</span>
                    <div className={styles.worldTriple}>
                      <NumberField key={`m${shape.id}-${shape.mass}`} label="kg" value={shape.mass} min={0.01} onCommit={(mass) => change(shape.id, { mass: Math.min(mass, 100000) })} />
                    </div>
                  </div>
                )}
              </div>
            )}

            <p className={`${styles.hint} ${styles.worldSource}`}>
              {motionHints[shape.motion]}
              {shape.motion !== "still" && (
                <>
                  {" "}
                  The code finds it with <code>world:object(&quot;{shape.key}&quot;)</code>.
                </>
              )}
            </p>

            <div className={styles.sideActions}>
              <button className={styles.quietButton} type="button" onClick={duplicate}>
                Duplicate
              </button>
              <button className={styles.dangerButton} type="button" onClick={remove}>
                Delete
              </button>
            </div>
          </section>
        ) : (
          <section className={styles.sideCard}>
            <h2>Shapes</h2>
            <p className={`${styles.hint} ${styles.worldSource}`}>
              Click a shape to change it. <kbd>W</kbd> moves, <kbd>E</kbd> turns, <kbd>R</kbd> sizes, <kbd>Delete</kbd> removes it and <kbd>Ctrl</kbd> <kbd>D</kbd> duplicates it.
            </p>
          </section>
        )}

        <section className={styles.sideCard}>
          <div className={styles.cardHead}>
            <h2>In this world</h2>
            <span className={styles.loopState}>
              {shapes.length} {shapes.length === 1 ? "shape" : "shapes"}
              {moving > 0 && ` · ${moving} move`}
            </span>
          </div>

          {shapes.length > 0 && (
            <ul className={styles.worldShapes} aria-label="Shapes">
              {shapes.map((item) => (
                <li key={item.id}>
                  <button type="button" aria-pressed={item.id === selected} onClick={() => setSelected(item.id === selected ? null : item.id)}>
                    <i className={item.motion !== "still" ? styles.worldMoving : ""} aria-hidden="true" />
                    {item.name}
                    <small>{item.motion === "still" ? item.kind : item.motion}</small>
                  </button>
                </li>
              ))}
            </ul>
          )}
        </section>

        {children}
      </aside>
    </div>
  );
}
