"use client";

import { createContext, use, useEffect, useState } from "react";

import styles from "./admin.module.css";

// The admin path for the fields of the landing editor that ask the server something
export const AdminPathContext = createContext("");

type Shown = { name: string; genre: string };

type Words = { genre: string; remove: string; pickGame: string; noGames: string };

// The games that run on the landing: picked from the real games of this server, the admin writes only their genre
export function GamePicker({ label, value, words, onChange }: { label: string; value: Shown[]; words: Words; onChange: (value: Shown[]) => void }) {
  const adminPath = use(AdminPathContext);
  const [games, setGames] = useState<{ id: string; name: string }[] | null>(null);

  useEffect(() => {
    let alive = true;

    fetch("/api/admin/games", { headers: { "X-Anteiku-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? (response.json() as Promise<{ games: { id: string; name: string }[] }>) : { games: [] }))
      .then((answer) => alive && setGames(answer.games))
      .catch(() => alive && setGames([]));

    return () => {
      alive = false;
    };
  }, [adminPath]);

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
        <select
          className={styles.pick}
          aria-label={words.pickGame}
          value=""
          onChange={(event) => event.target.value && onChange([...value, { name: event.target.value, genre: "" }])}
        >
          <option value="">+ {words.pickGame}</option>
          {left.map((game) => (
            <option key={game.id} value={game.name}>
              {game.name}
            </option>
          ))}
        </select>
      )}
    </fieldset>
  );
}
