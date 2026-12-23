"use client";

import { useState } from "react";

import { Select } from "@/components/ui/select";

import styles from "../../game.module.css";

export type SyncObject = {
  prefab: string;
  shape?: { kind?: string; radius?: number; height?: number; size?: number[] };
  center?: number[];
  maxSpeed?: number;
  step?: number;
  skin?: number;
};

const kinds = [
  { value: "capsule", label: "Capsule" },
  { value: "box", label: "Box" },
  { value: "sphere", label: "Sphere" },
];

const most = 64;

// What a room checks the synced objects of players with, one entry for each prefab. A client only names the prefab, so it can't pick its own speed
export function SyncedObjects({ gameId, templateId, objects, onSaved }: { gameId: string; templateId: string; objects: SyncObject[]; onSaved: (objects: SyncObject[]) => void }) {
  const [draft, setDraft] = useState(objects);
  const [open, setOpen] = useState<number | null>(null);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const changed = JSON.stringify(draft) !== JSON.stringify(objects);

  function change(index: number, next: Partial<SyncObject>) {
    setDraft((current) => current.map((item, at) => (at === index ? { ...item, ...next } : item)));
  }

  async function save() {
    const names = draft.map((item) => item.prefab.trim());

    if (names.some((name) => name === "")) {
      setProblem("Every object needs the name of its prefab.");
      return;
    }

    if (new Set(names).size !== names.length) {
      setProblem("A prefab is there twice.");
      return;
    }

    setPending(true);
    setProblem(null);

    const cleaned = draft.map((item, index) => ({ ...item, prefab: names[index] }));

    try {
      const response = await fetch("/api/game/rooms/templates/save", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, templateId, syncObjects: cleaned }),
      });

      if (response.ok) {
        setDraft(cleaned);
        onSaved(cleaned);
      } else {
        setProblem("It couldn't be saved, look at the sizes and the speeds.");
      }
    } catch {
      setProblem("It couldn't be saved. Try again.");
    }

    setPending(false);
  }

  function add() {
    setDraft((current) => [...current, { prefab: "", shape: { kind: "capsule", radius: 0.4, height: 1 }, center: [0, 0.9, 0], maxSpeed: 6, step: 0.3, skin: 0.08 }]);
    setOpen(draft.length);
  }

  return (
    <section className={styles.sideCard}>
      <div className={styles.cardHead}>
        <h2>Synced objects</h2>
        <button className={styles.quietButton} type="button" disabled={draft.length >= most} onClick={add}>
          Add
        </button>
      </div>

      <p className={styles.hint}>
        The shape and the speed the server checks each prefab with. Once one is here every prefab needs an entry, players can&apos;t make the others. Without any only the speed is checked, 10 m/s, and no walls. The log of the room names what is missing.
      </p>

      {draft.map((item, index) => (
        <Entry
          key={index}
          item={item}
          open={open === index}
          onToggle={() => setOpen(open === index ? null : index)}
          onChange={(next) => change(index, next)}
          onRemove={() => {
            setDraft((current) => current.filter((_, at) => at !== index));
            setOpen(null);
          }}
        />
      ))}

      {(changed || pending) && (
        <div className={styles.syncActions}>
          <button className="button" type="button" disabled={pending} onClick={save}>
            Save objects
          </button>
          <button
            className={styles.quietButton}
            type="button"
            disabled={pending}
            onClick={() => {
              setDraft(objects);
              setOpen(null);
              setProblem(null);
            }}
          >
            Undo
          </button>
        </div>
      )}

      {problem && <p className={styles.error}>{problem}</p>}
    </section>
  );
}

function Entry({ item, open, onToggle, onChange, onRemove }: { item: SyncObject; open: boolean; onToggle: () => void; onChange: (next: Partial<SyncObject>) => void; onRemove: () => void }) {
  const shape = item.shape ?? {};
  const kind = shape.kind ?? "capsule";
  const size = shape.size ?? [1, 1, 1];
  const center = item.center ?? [0, 0, 0];

  return (
    <div className={styles.syncObject}>
      <button className={styles.syncName} type="button" aria-expanded={open} onClick={onToggle}>
        <strong>{item.prefab || "New object"}</strong>
        <span>
          {kinds.find((one) => one.value === kind)?.label} · {item.maxSpeed ?? 10} m/s
        </span>
      </button>

      {open && (
        <div className={styles.syncFields}>
          <label className={styles.syncText}>
            <span>Prefab</span>
            <input type="text" maxLength={128} value={item.prefab} placeholder="Hero or res://hero.tscn" spellCheck={false} onChange={(event) => onChange({ prefab: event.target.value })} />
          </label>

          <Select label="Shape" value={kind} options={kinds} onChange={(value) => onChange({ shape: { ...shape, kind: value } })} />

          {kind !== "box" && <NumberField label="Radius" value={shape.radius ?? 0.4} least={0.01} most={20} onChange={(radius) => onChange({ shape: { ...shape, radius } })} />}
          {kind === "capsule" && <NumberField label="Height between the ends" value={shape.height ?? 1} least={0} most={20} onChange={(height) => onChange({ shape: { ...shape, height } })} />}
          {kind === "box" && <VectorField label="Size" value={size} least={0.01} most={20} onChange={(next) => onChange({ shape: { ...shape, size: next } })} />}

          <VectorField label="Center" value={center} least={-20} most={20} onChange={(next) => onChange({ center: next })} />
          <NumberField label="Max speed, m/s" value={item.maxSpeed ?? 10} least={0.1} most={1000} onChange={(maxSpeed) => onChange({ maxSpeed })} />
          <NumberField label="Step" value={item.step ?? 0.3} least={0} most={2} onChange={(step) => onChange({ step })} />
          <NumberField label="Skin" value={item.skin ?? 0.08} least={0} most={0.5} onChange={(skin) => onChange({ skin })} />

          <button className={styles.dangerButton} type="button" onClick={onRemove}>
            Remove
          </button>
        </div>
      )}
    </div>
  );
}

// What is typed stays as it is until it is a number in the range, like "0." on the way to 0.4
function NumberInput({ label, value, least, most: top, onChange }: { label: string; value: number; least: number; most: number; onChange: (value: number) => void }) {
  const [text, setText] = useState(String(value));

  return (
    <input
      type="text"
      inputMode="decimal"
      aria-label={label}
      value={text}
      onChange={(event) => {
        const next = Number(event.target.value.replace(",", "."));

        setText(event.target.value);

        if (event.target.value.trim() !== "" && Number.isFinite(next) && next >= least && next <= top) {
          onChange(next);
        }
      }}
      onBlur={() => setText(String(value))}
    />
  );
}

function NumberField({ label, ...input }: { label: string; value: number; least: number; most: number; onChange: (value: number) => void }) {
  return (
    <label className={styles.roomField}>
      <span>{label}</span>
      <NumberInput label={label} {...input} />
    </label>
  );
}

function VectorField({ label, value, least, most: top, onChange }: { label: string; value: number[]; least: number; most: number; onChange: (value: number[]) => void }) {
  return (
    <div className={styles.roomField}>
      <span>{label}</span>
      <span className={styles.syncVector}>
        {["x", "y", "z"].map((axis, index) => (
          <NumberInput key={axis} label={`${label} ${axis}`} value={value[index] ?? 0} least={least} most={top} onChange={(next) => onChange(value.map((one, at) => (at === index ? next : one)))} />
        ))}
      </span>
    </div>
  );
}
