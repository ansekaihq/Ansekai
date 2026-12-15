"use client";

import { useEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { timeAgo } from "@/lib/format";

import styles from "../game.module.css";
import own from "./content.module.css";

type ConfigType = "bool" | "int" | "float" | "string" | "json";

type Draft = {
  languages: string[];
  defaultLanguage: string;
  liveVersion: number;
  changed: boolean;
  texts: { key: string; values: Record<string, string> }[];
  config: { key: string; type: ConfigType; value: unknown }[];
  versions: { version: number; texts: number; config: number; createdAt: string; live: boolean }[];
};

type Patch = {
  texts?: Record<string, Record<string, string | null> | null>;
  config?: Record<string, { type: ConfigType; value: unknown } | null>;
  languages?: string[];
  defaultLanguage?: string;
};

const configTypes: ConfigType[] = ["bool", "int", "float", "string", "json"];
const languagePattern = /^[a-z]{2,3}(-[A-Za-z0-9]{2,8})*$/;
const keyPattern = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$/;
const importRows = 1000; // A request takes 640 KB, a big CSV goes in parts of this many rows

const errors: Record<string, string> = {
  invalid_key_name: "Keys use letters, digits, dots, dashes and underscores, and start with a letter or digit.",
  invalid_language: "Use a language code like en, tr or pt-BR.",
  invalid_value: "That value doesn't fit its type.",
  value_too_large: "That is too long.",
  too_many_keys: "A game holds at most 5000 texts and 500 config values.",
  nothing_to_publish: "Add a text or a config value first.",
  content_too_large: "One language came out over 2 MB, make the texts shorter.",
};

// Read a CSV of the first row key,en,tr and a text per cell, quotes as spreadsheets write them
function parseCsv(text: string): string[][] {
  const rows: string[][] = [];
  let row: string[] = [];
  let cell = "";
  let quoted = false;

  for (let index = 0; index < text.length; index++) {
    const letter = text[index];

    if (quoted) {
      if (letter === '"' && text[index + 1] === '"') {
        cell += '"';
        index++;
      } else if (letter === '"') {
        quoted = false;
      } else {
        cell += letter;
      }
    } else if (letter === '"') {
      quoted = true;
    } else if (letter === ",") {
      row.push(cell);
      cell = "";
    } else if (letter === "\n" || letter === "\r") {
      if (letter === "\r" && text[index + 1] === "\n") {
        index++;
      }

      row.push(cell);
      rows.push(row);
      row = [];
      cell = "";
    } else {
      cell += letter;
    }
  }

  if (cell !== "" || row.length > 0) {
    row.push(cell);
    rows.push(row);
  }

  return rows.filter((line) => line.some((value) => value !== ""));
}

function csvCell(value: string): string {
  return /[",\n\r]/.test(value) ? `"${value.replaceAll('"', '""')}"` : value;
}

function shownValue(type: ConfigType, value: unknown): string {
  return type === "string" ? String(value) : JSON.stringify(value);
}

// The typed text of a config value, undefined when it doesn't fit the type
function readValue(type: ConfigType, text: string): unknown {
  if (type === "string") {
    return text;
  }

  if (type === "bool") {
    return text === "true" ? true : text === "false" ? false : undefined;
  }

  if (type === "int") {
    return /^-?\d+$/.test(text.trim()) ? Number(text) : undefined;
  }

  if (type === "float") {
    const number = Number(text);
    return text.trim() !== "" && Number.isFinite(number) ? number : undefined;
  }

  try {
    return JSON.parse(text) as unknown;
  } catch {
    return undefined;
  }
}

// A cell starts again from the server when its text changes there, its key is the text
function TextCell({ value, missing, label, onSave }: { value: string; missing: boolean; label: string; onSave: (text: string) => void }) {
  const [text, setText] = useState(value);

  return (
    <textarea
      className={missing ? `${own.cell} ${own.missing}` : own.cell}
      aria-label={label}
      rows={1}
      value={text}
      placeholder={missing ? "Missing" : ""}
      onChange={(event) => setText(event.target.value)}
      onBlur={() => text !== value && onSave(text)}
    />
  );
}

function ConfigRow({ item, onSave, onDelete }: { item: Draft["config"][number]; onSave: (type: ConfigType, value: unknown) => Promise<boolean>; onDelete: () => void }) {
  const [text, setText] = useState(shownValue(item.type, item.value));
  const [wrong, setWrong] = useState(false);

  async function save(type: ConfigType, typed: string) {
    const value = readValue(type, typed);

    setWrong(value === undefined);

    if (value !== undefined && !(type === item.type && JSON.stringify(value) === JSON.stringify(item.value))) {
      setWrong(!(await onSave(type, value)));
    }
  }

  return (
    <li className={own.configRow}>
      <code>{item.key}</code>
      <select aria-label={`Type of ${item.key}`} value={item.type} onChange={(event) => void save(event.target.value as ConfigType, text)}>
        {configTypes.map((type) => (
          <option key={type}>{type}</option>
        ))}
      </select>
      {item.type === "bool" ? (
        <select className={own.cell} aria-label={`Value of ${item.key}`} value={text} onChange={(event) => void save("bool", event.target.value)}>
          <option>true</option>
          <option>false</option>
        </select>
      ) : (
        <input
          className={wrong ? `${own.cell} ${own.missing}` : own.cell}
          aria-label={`Value of ${item.key}`}
          aria-invalid={wrong}
          value={text}
          onChange={(event) => setText(event.target.value)}
          onBlur={() => void save(item.type, text)}
        />
      )}
      <button type="button" className={own.remove} aria-label={`Delete ${item.key}`} onClick={onDelete}>
        <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
          <path d="M6 6l12 12M18 6L6 18" />
        </svg>
      </button>
    </li>
  );
}

export function ContentEditor({ gameId }: { gameId: string }) {
  const [draft, setDraft] = useState<Draft | null>(null);
  const [failed, setFailed] = useState(false);
  const [tab, setTab] = useState<"texts" | "config">("texts");
  const [filter, setFilter] = useState("");
  const [newKey, setNewKey] = useState("");
  const [newLanguage, setNewLanguage] = useState("");
  const [problem, setProblem] = useState("");
  const [busy, setBusy] = useState(false);
  const [asking, setAsking] = useState<number | "publish" | null>(null);
  const [status, setStatus] = useState("");
  const file = useRef<HTMLInputElement>(null);

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/content?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setDraft((await response.json()) as Draft);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId]);

  // Every change goes at once, the answer is the whole draft again
  async function send(route: string, body: object): Promise<boolean> {
    setProblem("");

    try {
      const response = await fetch(`/api/game/content/${route}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, ...body }),
      });
      const answer = (await response.json().catch(() => null)) as (Draft & { error?: string }) | null;

      if (!response.ok || !answer) {
        setProblem(errors[answer?.error ?? ""] ?? "Couldn't save that. Try again.");
        return false;
      }

      setDraft(answer);
      return true;
    } catch {
      setProblem("Couldn't save that. Try again.");
      return false;
    }
  }

  const save = (patch: Patch) => send("save", patch);

  async function addKey() {
    const key = newKey.trim();

    if (!keyPattern.test(key)) {
      setProblem(errors.invalid_key_name);
      return;
    }

    const done = tab === "texts" ? await save({ texts: { [key]: {} } }) : await save({ config: { [key]: { type: "string", value: "" } } });

    if (done) {
      setNewKey("");
    }
  }

  async function addLanguage() {
    const language = newLanguage.trim();

    if (!draft || !languagePattern.test(language)) {
      setProblem(errors.invalid_language);
      return;
    }

    if (await save({ languages: [...draft.languages, language] })) {
      setNewLanguage("");
    }
  }

  async function importCsv(chosen: File) {
    if (!draft) {
      return;
    }

    const [head, ...rows] = parseCsv(await chosen.text());
    const languages = head?.slice(1).map((name) => name.trim()) ?? [];

    if (!head || head.length < 2 || languages.some((language) => !languagePattern.test(language))) {
      setProblem("The first row should be key and then the languages, like key,en,tr.");
      return;
    }

    setBusy(true);
    setStatus("");

    const added = languages.filter((language) => !draft.languages.includes(language));
    let saved = 0;

    for (let start = 0; start < rows.length; start += importRows) {
      const texts: NonNullable<Patch["texts"]> = {};

      for (const row of rows.slice(start, start + importRows)) {
        const values: Record<string, string> = {};

        languages.forEach((language, index) => {
          const text = row[index + 1] ?? "";

          if (text !== "") {
            values[language] = text;
          }
        });

        texts[(row[0] ?? "").trim()] = values;
      }

      // A cell left empty keeps the text that is there, an import never deletes
      if (!(await save({ texts, ...(start === 0 && added.length > 0 ? { languages: [...draft.languages, ...added] } : {}) }))) {
        break;
      }

      saved += Object.keys(texts).length;
    }

    setStatus(saved > 0 ? `Imported ${saved} ${saved === 1 ? "text" : "texts"}.` : "");
    setBusy(false);
  }

  function exportCsv() {
    if (!draft) {
      return;
    }

    const lines = [["key", ...draft.languages], ...draft.texts.map((text) => [text.key, ...draft.languages.map((language) => text.values[language] ?? "")])];
    const link = document.createElement("a");

    link.href = URL.createObjectURL(new Blob([lines.map((line) => line.map(csvCell).join(",")).join("\n")], { type: "text/csv" }));
    link.download = "texts.csv";
    link.click();
    URL.revokeObjectURL(link.href);
  }

  async function publish() {
    setBusy(true);
    setStatus("");

    if (await send("publish", {})) {
      setStatus("Published, players get it at their next start.");
    }

    setBusy(false);
    setAsking(null);
  }

  async function rollback(version: number) {
    setBusy(true);
    setStatus("");

    if (await send("rollback", { version })) {
      setStatus(`Version ${version} is live again.`);
    }

    setBusy(false);
    setAsking(null);
  }

  if (!draft) {
    return failed ? <p className={styles.error}>Couldn&apos;t load the content. Try again.</p> : null;
  }

  const search = filter.trim().toLowerCase();
  const texts = draft.texts.filter((text) => text.key.toLowerCase().includes(search) || Object.values(text.values).some((value) => value.toLowerCase().includes(search)));
  const config = draft.config.filter((item) => item.key.toLowerCase().includes(search));
  const missing = draft.texts.reduce((count, text) => count + draft.languages.filter((language) => !text.values[language]).length, 0);
  const live = draft.versions.find((version) => version.live);

  return (
    <>
      <section className={styles.card} aria-label="Publish">
        <div className={styles.cardHead}>
          <h2>{live ? `Version ${live.version} is live` : "Nothing is live yet"}</h2>
          <button className="button" type="button" disabled={busy || (!draft.changed && live !== undefined)} onClick={() => setAsking("publish")}>
            Publish
          </button>
        </div>

        <p className={styles.hint}>
          {draft.changed
            ? "The draft has changes that players don't see yet."
            : live
              ? "Players have what you see below."
              : "Players get nothing until the first publish, games show the texts they ship with."}
        </p>

        {draft.versions.length > 0 && (
          <ul className={own.versions} aria-label="Versions">
            {draft.versions.slice(0, 8).map((version) => (
              <li key={version.version}>
                <b>Version {version.version}</b>
                <small>
                  {version.texts} {version.texts === 1 ? "text" : "texts"}, {version.config} config · {timeAgo(version.createdAt)}
                </small>
                {version.live ? (
                  <span className={own.liveTag}>Live</span>
                ) : (
                  <button type="button" className={styles.quietButton} disabled={busy} onClick={() => setAsking(version.version)}>
                    Make live
                  </button>
                )}
              </li>
            ))}
          </ul>
        )}

        <span role="status" className={own.status}>
          {status}
        </span>
      </section>

      <section className={styles.card} aria-label="Languages">
        <div className={styles.cardHead}>
          <h2>Languages</h2>
        </div>

        <p className={styles.hint}>A player gets its own language, then the one it is a dialect of, then the default. A text missing in a language shows the default one.</p>

        <ul className={own.languages}>
          {draft.languages.map((language) => (
            <li key={language} className={language === draft.defaultLanguage ? own.defaultLanguage : undefined}>
              <code>{language}</code>
              {language === draft.defaultLanguage ? (
                <small>Default</small>
              ) : (
                <>
                  <button type="button" onClick={() => void save({ defaultLanguage: language })}>
                    Make default
                  </button>
                  <button type="button" className={own.remove} aria-label={`Remove ${language}`} onClick={() => void save({ languages: draft.languages.filter((item) => item !== language) })}>
                    <svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
                      <path d="M6 6l12 12M18 6L6 18" />
                    </svg>
                  </button>
                </>
              )}
            </li>
          ))}
          <li className={own.addLanguage}>
            <form
              onSubmit={(event) => {
                event.preventDefault();
                void addLanguage();
              }}
            >
              <input aria-label="New language" placeholder="fr" value={newLanguage} onChange={(event) => setNewLanguage(event.target.value)} />
              <button type="submit" className={styles.quietButton} disabled={newLanguage.trim() === ""}>
                Add
              </button>
            </form>
          </li>
        </ul>
      </section>

      <section className={styles.card} aria-label="Entries">
        <div className={own.toolbar}>
          <div className={styles.segmented} role="group" aria-label="Kind">
            <button type="button" aria-pressed={tab === "texts"} onClick={() => setTab("texts")}>
              Texts · {draft.texts.length}
            </button>
            <button type="button" aria-pressed={tab === "config"} onClick={() => setTab("config")}>
              Config · {draft.config.length}
            </button>
          </div>

          <div className={styles.searchBox}>
            <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
              <circle cx="11" cy="11" r="7" />
              <path d="m20 20-3.5-3.5" />
            </svg>
            <input type="search" aria-label="Search" placeholder="Search" value={filter} onChange={(event) => setFilter(event.target.value)} />
          </div>

          {tab === "texts" && (
            <>
              <button type="button" className={styles.quietButton} disabled={busy} onClick={() => file.current?.click()}>
                Import CSV
              </button>
              <button type="button" className={styles.quietButton} disabled={draft.texts.length === 0} onClick={exportCsv}>
                Export CSV
              </button>
              <input
                ref={file}
                type="file"
                accept=".csv,text/csv"
                hidden
                onChange={(event) => {
                  const chosen = event.target.files?.[0];

                  event.target.value = "";

                  if (chosen) {
                    void importCsv(chosen);
                  }
                }}
              />
            </>
          )}
        </div>

        {tab === "texts" && missing > 0 && (
          <p className={styles.hint}>
            {missing} {missing === 1 ? "translation is" : "translations are"} missing, players see the default language there.
          </p>
        )}

        {tab === "texts" ? (
          <div className={own.tableScroll}>
            <table className={own.table}>
              <thead>
                <tr>
                  <th>Key</th>
                  {draft.languages.map((language) => (
                    <th key={language}>{language}</th>
                  ))}
                  <th aria-label="Delete" />
                </tr>
              </thead>
              <tbody>
                {texts.map((text) => (
                  <tr key={text.key}>
                    <td>
                      <code>{text.key}</code>
                    </td>
                    {draft.languages.map((language) => (
                      <td key={language}>
                        <TextCell
                          key={text.values[language] ?? ""}
                          value={text.values[language] ?? ""}
                          missing={!text.values[language]}
                          label={`${text.key} in ${language}`}
                          onSave={(typed) => void save({ texts: { [text.key]: { [language]: typed === "" ? null : typed } } })}
                        />
                      </td>
                    ))}
                    <td>
                      <button type="button" className={own.remove} aria-label={`Delete ${text.key}`} onClick={() => void save({ texts: { [text.key]: null } })}>
                        <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
                          <path d="M6 6l12 12M18 6L6 18" />
                        </svg>
                      </button>
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        ) : (
          <ul className={own.configList} aria-label="Config">
            {config.map((item) => (
              <ConfigRow
                key={`${item.key}:${item.type}:${JSON.stringify(item.value)}`}
                item={item}
                onSave={(type, value) => save({ config: { [item.key]: { type, value } } })}
                onDelete={() => void save({ config: { [item.key]: null } })}
              />
            ))}
          </ul>
        )}

        {(tab === "texts" ? draft.texts : draft.config).length === 0 && (
          <p className={styles.hint}>{tab === "texts" ? "No texts yet. Add a key below or import a CSV." : "No config yet. Add a key below, then pick its type."}</p>
        )}

        <form
          className={own.addKey}
          onSubmit={(event) => {
            event.preventDefault();
            void addKey();
          }}
        >
          <input aria-label="New key" placeholder={tab === "texts" ? "menu.play" : "shop.gem_price"} value={newKey} onChange={(event) => setNewKey(event.target.value)} />
          <button type="submit" className="button" disabled={newKey.trim() === ""}>
            Add key
          </button>
        </form>

        {problem && <p className={styles.error}>{problem}</p>}
      </section>

      {asking !== null && (
        <ConfirmDialog
          title={asking === "publish" ? "Publish the draft?" : `Make version ${asking} live?`}
          subject={asking === "publish" ? `Version ${(draft.versions[0]?.version ?? 0) + 1}` : `Version ${asking}`}
          text={
            asking === "publish"
              ? "Every player gets these texts and config at the next start of the game."
              : "Players go back to this version at their next start. The draft keeps your newest edits."
          }
          action={asking === "publish" ? "Publish" : "Make it live"}
          pending={busy}
          onClose={() => setAsking(null)}
          onConfirm={() => void (asking === "publish" ? publish() : rollback(asking))}
        />
      )}
    </>
  );
}
