"use client";

import { useId, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";

import { CopyButton } from "./copy-button";
import { useFocusBack, type Ask, type JamWords } from "./jam-tools";
import styles from "./jams.module.css";

const itchPage = "itch.io/user/settings/oauth-apps";

// The application on itch.io that lets people show who they are there. Set up it is one quiet line, before that it shows the way
export function JamItch({ clientId, callback, ask, words, onSaved }: { clientId: string; callback: string; ask: Ask; words: JamWords; onSaved: (clientId: string) => void }) {
  const [changing, setChanging] = useState(false);
  const [value, setValue] = useState(clientId);
  const [busy, setBusy] = useState(false);
  const [turningOff, setTurningOff] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const id = useId();
  const startedBy = useFocusBack(turningOff || busy);
  const [beforeLink, afterLink] = words.itchOpen.split("{link}");

  async function send(next: string) {
    setBusy(true);
    setProblem(null);

    const answer = await ask("/itch", { clientId: next });

    setBusy(false);
    setTurningOff(false);

    if (answer.ok) {
      setChanging(false);
      onSaved(next);
    } else {
      setProblem(answer.text);
    }
  }

  function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    const next = value.trim();

    // An empty one would turn the sign in off, that has a button of its own
    if (next) {
      void send(next);
    } else {
      setProblem(words.errors.invalid_client_id);
    }
  }

  return (
    <section className={styles.card} aria-labelledby={`${id}-title`}>
      <header className={styles.head}>
        <h2 id={`${id}-title`}>{words.itchTitle}</h2>
        {clientId && (
          <span className={styles.actions}>
            <button
              className={styles.plain}
              type="button"
              aria-expanded={changing}
              onClick={() => {
                setChanging(!changing);
                setValue(clientId);
                setProblem(null);
              }}
            >
              {words.change}
            </button>
            <button
              className={styles.plain}
              type="button"
              onClick={(event) => {
                startedBy(event.currentTarget);
                setTurningOff(true);
              }}
            >
              {words.turnOff}
            </button>
          </span>
        )}
      </header>

      <p className={styles.hint}>{clientId ? words.itchOn : words.itchOff}</p>

      {(!clientId || changing) && (
        <ol className={styles.steps}>
          <li>
            <p>
              {beforeLink}
              <a href={`https://${itchPage}`} target="_blank" rel="noreferrer">
                {itchPage}
              </a>
              {afterLink}
            </p>
          </li>
          <li>
            <p>{words.itchMake}</p>
            <div className={styles.copied}>
              <code>{callback}</code>
              <CopyButton text={callback} label={words.copyAddress} words={words} />
            </div>
          </li>
          <li>
            <p>{words.itchBring}</p>
            <form className={styles.together} onSubmit={save} noValidate>
              <input
                className={styles.input}
                type="text"
                autoComplete="off"
                spellCheck={false}
                maxLength={128}
                aria-label={words.clientId}
                aria-invalid={problem !== null}
                aria-describedby={problem ? `${id}-problem` : undefined}
                placeholder={words.clientId}
                value={value}
                onChange={(event) => {
                  setValue(event.target.value);
                  setProblem(null);
                }}
              />
              <button className={styles.dark} type="submit" disabled={busy}>
                {busy ? words.saving : words.save}
              </button>
            </form>
          </li>
        </ol>
      )}

      {problem && (
        <p className={styles.problem} id={`${id}-problem`} role="alert">
          {problem}
        </p>
      )}

      {turningOff && (
        <ConfirmDialog
          title={words.turnOffTitle}
          text={words.turnOffText}
          action={words.turnOff}
          cancel={words.cancel}
          waiting={words.waiting}
          pending={busy}
          onConfirm={() => void send("")}
          onClose={() => setTurningOff(false)}
        />
      )}
    </section>
  );
}
