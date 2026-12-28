"use client";

import { useCallback, useEffect, useMemo, useRef, useState } from "react";

import { Empty } from "@/components/ui/empty";
import type { Language } from "@/lib/i18n";
import type { AdminJam, AdminJams } from "@/lib/jams";

import { JamDetails } from "./jam-details";
import { JamEditor } from "./jam-editor";
import { JamItch } from "./jam-itch";
import { JamGives, JamPlaces, JamState } from "./jam-parts";
import { jamServer, type JamWords } from "./jam-tools";
import styles from "./jams.module.css";

type RowsProps = { jams: AdminJam[]; label: string; words: JamWords; language: Language; onOpen: (id: string) => void };

function JamRows({ jams, label, words, language, onOpen }: RowsProps) {
  return (
    <ul className={styles.list} aria-label={label}>
      {jams.map((jam) => (
        <li key={jam.id}>
          <button className={styles.jam} id={`jam-${jam.id}`} type="button" onClick={() => onOpen(jam.id)}>
            <span className={styles.who}>
              <b>{jam.name}</b>
              <JamGives jam={jam} words={words} language={language} />
            </span>
            <JamPlaces jam={jam} words={words} />
            <JamState jam={jam} words={words} language={language} />
            <svg className={styles.chevron} viewBox="0 0 24 24" aria-hidden="true">
              <path d="M9.5 5.5L16 12l-6.5 6.5" />
            </svg>
          </button>
        </li>
      ))}
    </ul>
  );
}

// The game jams this server helps: a list, one of them opened, and the drawer that adds or changes one
export function Jams({ adminPath, words, language }: { adminPath: string; words: JamWords; language: Language }) {
  const [known, setKnown] = useState<AdminJams | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [opened, setOpened] = useState<string | null>(null);
  const [editing, setEditing] = useState<AdminJam | "new" | null>(null);
  const title = useRef<HTMLHeadingElement>(null);
  const left = useRef<string | null>(null); // The jam that was open last, its row has the focus after the way back
  const moved = useRef(false); // The card of itch.io stands above the list until it is set up and below it after that
  const ask = useMemo(() => jamServer(adminPath, words, language), [adminPath, words, language]);

  const load = useCallback(async () => {
    const answer = await ask<AdminJams>("");

    if (answer.ok) {
      setKnown(answer.body);
      setProblem(null);
    } else {
      setProblem(answer.text);
    }
  }, [ask]);

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  useEffect(() => {
    if (opened) {
      left.current = opened;
    } else if (left.current) {
      (document.getElementById(`jam-${left.current}`) ?? title.current)?.focus();
      left.current = null;
    }
  }, [opened]);

  const clientId = known?.itchClientId;

  useEffect(() => {
    if (moved.current) {
      moved.current = false;
      title.current?.focus();
    }
  }, [clientId]);

  // A jam that was changed takes the place of the old one, a new one stands first
  function keep(jam: AdminJam) {
    setKnown((now) => now && { ...now, jams: now.jams.some((other) => other.id === jam.id) ? now.jams.map((other) => (other.id === jam.id ? jam : other)) : [jam, ...now.jams] });
  }

  const failure = problem && (
    <section className={styles.card}>
      <p className={styles.problem} role="alert">
        {problem}
      </p>
      <button className={styles.more} type="button" onClick={() => void load()}>
        {words.again}
      </button>
    </section>
  );

  if (!known) {
    return (
      failure || (
        <section className={styles.card} aria-hidden="true">
          <ul className={styles.list}>
            {Array.from({ length: 3 }, (_, index) => (
              <li key={index} className={styles.skeleton} />
            ))}
          </ul>
        </section>
      )
    );
  }

  const jam = known.jams.find((one) => one.id === opened);
  const running = known.jams.filter((one) => !one.over);
  const over = known.jams.filter((one) => one.over);

  const itch = (
    <JamItch
      clientId={known.itchClientId}
      callback={known.itchCallback}
      ask={ask}
      words={words}
      onSaved={(next) => {
        moved.current = true;
        setKnown({ ...known, itchClientId: next });
      }}
    />
  );

  return (
    <>
      {failure}

      {jam ? (
        <JamDetails
          key={jam.id}
          jam={jam}
          ask={ask}
          words={words}
          language={language}
          onBack={() => setOpened(null)}
          onEdit={() => setEditing(jam)}
          onChanged={keep}
          onRemoved={() => {
            setKnown({ ...known, jams: known.jams.filter((one) => one.id !== jam.id) });
            setOpened(null);
          }}
          onMembers={() => void load()}
        />
      ) : (
        <>
          {!known.itchClientId && itch}

          <section className={styles.card}>
            <header className={styles.head}>
              <h2 ref={title} tabIndex={-1}>
                {words.list}
              </h2>
              {running.length > 0 && (
                <button className={styles.dark} type="button" onClick={() => setEditing("new")}>
                  {words.add}
                </button>
              )}
            </header>

            {running.length > 0 ? (
              <JamRows jams={running} label={words.list} words={words} language={language} onOpen={setOpened} />
            ) : (
              <Empty
                icon={<path d="M7.5 8h9a4.5 4.5 0 014.4 5.4l-.6 3a2.4 2.4 0 01-4.3.9L14.5 15h-5L8 17.3a2.4 2.4 0 01-4.3-.9l-.6-3A4.5 4.5 0 017.5 8zM8.5 10.3v2.6M7.2 11.6h2.6M14.8 11.6h.01M16.8 11.6h.01M12 8V5.5" />}
                title={over.length > 0 ? words.noneRuns : words.emptyTitle}
                action={
                  <button type="button" onClick={() => setEditing("new")}>
                    {words.add}
                  </button>
                }
              >
                {words.emptyText}
              </Empty>
            )}
          </section>

          {over.length > 0 && (
            <section className={styles.card}>
              <h2>{words.overList}</h2>
              <JamRows jams={over} label={words.overList} words={words} language={language} onOpen={setOpened} />
            </section>
          )}

          {known.itchClientId && itch}
        </>
      )}

      {editing && (
        <JamEditor
          jam={editing === "new" ? null : editing}
          free={known.free}
          ask={ask}
          words={words}
          onClose={() => setEditing(null)}
          onKept={keep}
          onSaved={(saved) => {
            keep(saved);
            setEditing(null);
            setOpened(saved.id);
          }}
        />
      )}
    </>
  );
}
