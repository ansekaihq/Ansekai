"use client";

import { useEffect, useState } from "react";

import { Select } from "@/components/ui/select";

import { useAdmin } from "./admin-calls";
import styles from "./admin.module.css";

type Shown = { name: string; genre: string };

type Words = { genre: string; remove: string; pickGame: string; noGames: string };

// The games that run on the landing: picked from the real games of this server, the admin writes only their genre
export function GamePicker({ label, value, words, onChange }: { label: string; value: Shown[]; words: Words; onChange: (value: Shown[]) => void }) {
  const admin = useAdmin();
  const [games, setGames] = useState<{ id: string; name: string }[] | null>(null);

  useEffect(() => {
    let alive = true;

    void admin.get<{ games: { id: string; name: string }[] }>("/api/admin/games").then(({ ok, body }) => alive && setGames((ok && body?.games) || []));

    return () => {
      alive = false;
    };
  }, [admin]);

  const left = (games ?? []).filter((game) => !value.some((shown) => shown.name === game.name));

  return (
    <fieldset className={styles.list}>
      <legend>{label}</legend>

      {value.map((shown, index) => (
        <div key={shown.name} className={styles.item}>
          <div className={styles.picked}>
            <b>{shown.name}</b>
            <label className={styles.field}>
              <span>{words.genre}</span>
              <input value={shown.genre} onChange={(event) => onChange(value.map((old, position) => (position === index ? { ...old, genre: event.target.value } : old)))} />
            </label>
          </div>
          <button className={styles.remove} type="button" aria-label={words.remove} title={words.remove} onClick={() => onChange(value.filter((_, position) => position !== index))}>
            ×
          </button>
        </div>
      ))}

      {games?.length === 0 && <p className={styles.hint}>{words.noGames}</p>}

      {left.length > 0 && (
        <Select
          className={styles.pick}
          label={words.pickGame}
          value=""
          placeholder={`+ ${words.pickGame}`}
          options={left.map((game) => ({ value: game.name, label: game.name }))}
          onChange={(name) => onChange([...value, { name, genre: "" }])}
        />
      )}
    </fieldset>
  );
}
