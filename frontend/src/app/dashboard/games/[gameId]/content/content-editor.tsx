"use client";

import { useEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Select } from "@/components/ui/select";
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

const typeOptions: { value: ConfigType; label: string }[] = [
  { value: "bool", label: "bool" },
  { value: "int", label: "int" },
  { value: "float", label: "float" },
  { value: "string", label: "string" },
  { value: "json", label: "json" },
];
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
  version_live: "The live version can't be deleted, make another one live first.",
};

// Languages a game often adds, the field also takes any other code
const commonLanguages = ["en", "tr", "de", "fr", "es", "pt-BR", "pt", "it", "ru", "uk", "pl", "nl", "sv", "fi", "no", "da", "cs", "hu", "ro", "el", "ar", "he", "fa", "hi", "id", "ms", "th", "vi", "ja", "ko", "zh-Hans", "zh-Hant", "bg", "hr", "sr", "sk", "lt", "lv", "et", "ca", "fil", "bn", "ur"];

const shownVersions = 5;

// What a game often changes without a build, one click adds it to an empty config
const configIdeas: { key: string; type: ConfigType; value: unknown }[] = [
  { key: "event.winter", type: "bool", value: false },
  { key: "shop.gem_price", type: "int", value: 100 },
  { key: "match.round_seconds", type: "float", value: 90 },
  { key: "news.message", type: "string", value: "" },
];

// The name of a language in English, the code when the browser doesn't know it
function languageName(code: string): string {
  try {
    return new Intl.DisplayNames(["en"], { type: "language" }).of(code) ?? code;
  } catch {
    return code;
  }
}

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
      <Select small label={`Type of ${item.key}`} value={item.type} options={typeOptions} onChange={(type) => void save(type as ConfigType, text)} />
      {item.type === "bool" ? (
        <div className={`${styles.segmented} ${own.boolValue}`} role="group" aria-label={`Value of ${item.key}`}>
          {["true", "false"].map((flag) => (
            <button key={flag} type="button" aria-pressed={text === flag} onClick={() => void save("bool", flag)}>
              {flag}
            </button>
          ))}
        </div>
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
  const [asking, setAsking] = useState<{ kind: "publish" } | { kind: "rollback" | "delete"; version: number } | null>(null);
  const [chosen, setChosen] = useState(""); // The language being translated, empty picks the one with most missing
  const [everyLanguage, setEveryLanguage] = useState(false);
  const [onlyMissing, setOnlyMissing] = useState(false);
  const [allVersions, setAllVersions] = useState(false);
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

  async function importCsv(picked: File) {
    if (!draft) {
      return;
    }

    const [head, ...rows] = parseCsv(await picked.text());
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

  // A file to fill in a spreadsheet, with the languages of the game as its columns
  function sampleCsv() {
    if (!draft) {
      return;
    }

    const rows = [
      ["key", ...draft.languages],
      ["menu.play", ...draft.languages.map((language) => (language === draft.defaultLanguage ? "Play" : ""))],
      ["shop.buy", ...draft.languages.map((language) => (language === draft.defaultLanguage ? "Buy for {price}" : ""))],
    ];
    const link = document.createElement("a");

    link.href = URL.createObjectURL(new Blob([rows.map((row) => row.map(csvCell).join(",")).join("\n")], { type: "text/csv" }));
    link.download = "texts-sample.csv";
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

  async function deleteVersion(version: number) {
    setBusy(true);
    setStatus("");

    if (await send("versions/delete", { version })) {
      setStatus(`Version ${version} is deleted.`);
    }

    setBusy(false);
    setAsking(null);
  }

  if (!draft) {
    return failed ? <p className={styles.error}>Couldn&apos;t load the content. Try again.</p> : null;
  }

  const fallback = draft.defaultLanguage;
  const others = draft.languages.filter((language) => language !== fallback);
  const missingIn = (language: string) => draft.texts.filter((text) => !text.values[language]).length;
  const done = (language: string) => (draft.texts.length === 0 ? 100 : Math.round(((draft.texts.length - missingIn(language)) / draft.texts.length) * 100));

  // The language being translated: the chosen one while it is still there, else the one with most to do
  const target = others.includes(chosen) ? chosen : (others.toSorted((first, second) => missingIn(second) - missingIn(first))[0] ?? "");
  const columns = everyLanguage ? draft.languages : [fallback, ...(target ? [target] : [])];
  const search = filter.trim().toLowerCase();
  const texts = draft.texts.filter(
    (text) =>
      (!onlyMissing || columns.some((language) => !text.values[language])) &&
      (text.key.toLowerCase().includes(search) || Object.values(text.values).some((value) => value.toLowerCase().includes(search))),
  );
  const config = draft.config.filter((item) => item.key.toLowerCase().includes(search));
  const live = draft.versions.find((version) => version.live);
  const versions = allVersions ? draft.versions : draft.versions.slice(0, shownVersions);

  return (
    <>
      <section className={styles.card} aria-label="Publish">
        <div className={styles.cardHead}>
          <h2>{live ? `Version ${live.version} is live` : "Nothing is live yet"}</h2>
          <button className="button" type="button" disabled={busy || (!draft.changed && live !== undefined)} onClick={() => setAsking({ kind: "publish" })}>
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
          <ul className={allVersions ? `${own.versions} ${own.versionsOpen}` : own.versions} aria-label="Versions">
            {versions.map((version) => (
              <li key={version.version}>
                <b>Version {version.version}</b>
                <small>
                  {version.texts} {version.texts === 1 ? "text" : "texts"}, {version.config} config · {timeAgo(version.createdAt)}
                </small>
                {version.live ? (
                  <span className={own.liveTag}>Live</span>
                ) : (
                  <span className={own.versionActions}>
                    <button type="button" className={styles.quietButton} disabled={busy} onClick={() => setAsking({ kind: "rollback", version: version.version })}>
                      Make live
                    </button>
                    <button type="button" className={own.remove} aria-label={`Delete version ${version.version}`} disabled={busy} onClick={() => setAsking({ kind: "delete", version: version.version })}>
                      <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                        <path d="M4.5 7h15M10 11v6M14 11v6M6.5 7l1 12.5h9l1-12.5M9.5 7V4.5h5V7" />
                      </svg>
                    </button>
                  </span>
                )}
              </li>
            ))}
          </ul>
        )}

        {draft.versions.length > shownVersions && (
          <button type="button" className={own.more} onClick={() => setAllVersions((open) => !open)}>
            {allVersions ? "Show fewer" : `Show all ${draft.versions.length} versions`}
          </button>
        )}

        <span role="status" className={own.status}>
          {status}
        </span>
      </section>

      <section className={styles.card} aria-label="Languages">
        <div className={`${styles.cardHead} ${own.languagesHead}`}>
          <h2>Languages · {draft.languages.length}</h2>
          <form
            className={own.addLanguage}
            onSubmit={(event) => {
              event.preventDefault();
              void addLanguage();
            }}
          >
            <input aria-label="New language" placeholder="Add a language, like fr" list="content-languages" value={newLanguage} onChange={(event) => setNewLanguage(event.target.value)} />
            <datalist id="content-languages">
              {commonLanguages
                .filter((code) => !draft.languages.includes(code))
                .map((code) => (
                  <option key={code} value={code}>
                    {languageName(code)}
                  </option>
                ))}
            </datalist>
            <button type="submit" className={styles.quietButton} disabled={newLanguage.trim() === ""}>
              Add
            </button>
          </form>
        </div>

        <p className={styles.hint}>A player gets its own language, then the one it is a dialect of, then the default. Pick a language to translate it next to the default one.</p>

        <div className={own.languages} role="group" aria-label="Language to translate">
          <span className={own.defaultLanguage} title="The default language">
            <code>{fallback}</code>
            <span>{languageName(fallback)}</span>
            <small>Default</small>
          </span>
          {others.map((language) => (
            <button key={language} type="button" aria-pressed={language === target && !everyLanguage} onClick={() => { setChosen(language); setEveryLanguage(false); }}>
              <code>{language}</code>
              <span>{languageName(language)}</span>
              <small className={done(language) === 100 ? own.complete : undefined}>{done(language)}%</small>
            </button>
          ))}
        </div>

        {target && !everyLanguage && (
          <div className={own.languageBar}>
            <span>
              <b>{languageName(target)}</b> · {missingIn(target) === 0 ? "every text is translated" : `${missingIn(target)} ${missingIn(target) === 1 ? "text" : "texts"} missing`}
            </span>
            <button type="button" className={styles.quietButton} onClick={() => void save({ defaultLanguage: target })}>
              Make default
            </button>
            <button type="button" className={styles.quietButton} onClick={() => void save({ languages: draft.languages.filter((item) => item !== target) })}>
              Remove
            </button>
          </div>
        )}
      </section>

      <section className={styles.card} aria-label="Entries">
        <input
          ref={file}
          type="file"
          accept=".csv,text/csv"
          hidden
          onChange={(event) => {
            const picked = event.target.files?.[0];

            event.target.value = "";

            if (picked) {
              void importCsv(picked);
            }
          }}
        />

        <div className={own.toolbar}>
          <div className={styles.segmented} role="group" aria-label="Kind">
            <button type="button" aria-pressed={tab === "texts"} onClick={() => setTab("texts")}>
              Texts · {draft.texts.length}
            </button>
            <button type="button" aria-pressed={tab === "config"} onClick={() => setTab("config")}>
              Config · {draft.config.length}
            </button>
          </div>

          {(tab === "texts" ? draft.texts : draft.config).length > 0 && (
            <div className={styles.searchBox}>
              <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
                <circle cx="11" cy="11" r="7" />
                <path d="m20 20-3.5-3.5" />
              </svg>
              <input type="search" aria-label="Search" placeholder="Search" value={filter} onChange={(event) => setFilter(event.target.value)} />
            </div>
          )}

          {tab === "texts" && draft.texts.length > 0 && (
            <>
              <button type="button" className={styles.quietButton} disabled={busy} onClick={() => file.current?.click()}>
                Import CSV
              </button>
              <button type="button" className={styles.quietButton} onClick={exportCsv}>
                Export CSV
              </button>
            </>
          )}
        </div>

        {tab === "texts" && draft.texts.length > 0 && (
          <div className={own.filters}>
            <label>
              <input type="checkbox" checked={onlyMissing} onChange={(event) => setOnlyMissing(event.target.checked)} />
              Only missing
            </label>
            {others.length > 1 && (
              <label>
                <input type="checkbox" checked={everyLanguage} onChange={(event) => setEveryLanguage(event.target.checked)} />
                Every language at once
              </label>
            )}
          </div>
        )}

        {tab === "texts" ? (
          draft.texts.length > 0 && (
          <div className={own.tableScroll}>
            <table className={own.table}>
              <thead>
                <tr>
                  <th>Key</th>
                  {columns.map((language) => (
                    <th key={language}>
                      {languageName(language)} <code>{language}</code>
                    </th>
                  ))}
                  <th aria-label="Delete" />
                </tr>
              </thead>
              <tbody>
                {texts.map((text) => (
                  <tr key={text.key}>
                    <td>
                      <code title={text.key}>{text.key}</code>
                    </td>
                    {columns.map((language) => (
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
          )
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

        {tab === "texts" && draft.texts.length === 0 && (
          <div className={own.empty}>
            <span className={own.emptyIcon} aria-hidden="true">
              <svg viewBox="0 0 24 24" width="26" height="26" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round">
                <path d="M4 5h8M8 5v2M5.5 7c.5 3 2.5 5 5 6M10.5 7c-.5 3-2.5 5-5.5 6.5M13 20l4-9 4 9M14.3 17h5.4" />
              </svg>
            </span>
            <h3>Your texts live here</h3>
            <p>Give each text a key, write it once in every language, and players get their own one at the next start.</p>

            <div className={own.emptyActions}>
              <button type="button" className="button" disabled={busy} onClick={() => file.current?.click()}>
                Import CSV
              </button>
              <button type="button" className={styles.quietButton} onClick={sampleCsv}>
                Download a sample
              </button>
            </div>
          </div>
        )}

        {tab === "config" && draft.config.length === 0 && (
          <div className={own.empty}>
            <span className={own.emptyIcon} aria-hidden="true">
              <svg viewBox="0 0 24 24" width="26" height="26" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round">
                <path d="M4 7h10M18 7h2M4 17h4M12 17h8M14 4.5v5M8 14.5v5" />
              </svg>
            </span>
            <h3>Change your game without a build</h3>
            <p>Prices, events and numbers of balance, read with a fallback so the game works before the first publish. Start with one of these:</p>

            <div className={own.suggestions}>
              {configIdeas.map((idea) => (
                <button key={idea.key} type="button" onClick={() => void save({ config: { [idea.key]: { type: idea.type, value: idea.value } } })}>
                  <code>{idea.key}</code>
                  <small>{idea.type}</small>
                </button>
              ))}
            </div>
          </div>
        )}

        {tab === "texts" && draft.texts.length > 0 && texts.length === 0 && <p className={styles.hint}>Nothing matches. {onlyMissing ? "Every text here is translated." : ""}</p>}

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

      {asking && (
        <ConfirmDialog
          title={asking.kind === "publish" ? "Publish the draft?" : asking.kind === "rollback" ? `Make version ${asking.version} live?` : `Delete version ${asking.version}?`}
          subject={asking.kind === "publish" ? "A new version" : `Version ${asking.version}`}
          text={
            asking.kind === "publish"
              ? "Every player gets these texts and config at the next start of the game."
              : asking.kind === "rollback"
                ? "Players go back to this version at their next start. The draft keeps your newest edits."
                : "It goes for good and its number isn't used again. The draft and the live version stay."
          }
          action={asking.kind === "publish" ? "Publish" : asking.kind === "rollback" ? "Make it live" : "Delete it"}
          pending={busy}
          onClose={() => setAsking(null)}
          onConfirm={() => void (asking.kind === "publish" ? publish() : asking.kind === "rollback" ? rollback(asking.version) : deleteVersion(asking.version))}
        />
      )}
    </>
  );
}
