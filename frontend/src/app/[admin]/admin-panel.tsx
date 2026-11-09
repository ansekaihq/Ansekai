"use client";

import Link from "next/link";
import { useState } from "react";

import { Logo } from "@/components/logo";
import { Segmented } from "@/components/ui/segmented";
import { SwitchRow } from "@/components/ui/switch";
import { dictionaries, languages, type Dictionary, type Language } from "@/lib/i18n";
import { defaultContent, landingContent, sectionOrder, type LandingContent, type SectionId, type StoredContent } from "@/lib/landing";
import type { AdminState } from "@/lib/site-fetch";

import styles from "./admin.module.css";

type Tab = "site" | "landing";

type Words = Dictionary["admin"];

type Json = string | boolean | Json[] | { [key: string]: Json };

function labelOf(words: Words, key: string) {
  return words.fields[key] ?? key.replace(/([A-Z])/g, " $1").replace(/^./, (letter) => letter.toUpperCase());
}

// A new row of a list takes the shape of the first one, with every word empty
function blank(sample: Json): Json {
  if (typeof sample === "string") {
    return "";
  }

  if (typeof sample === "boolean") {
    return sample;
  }

  if (Array.isArray(sample)) {
    return [];
  }

  return Object.fromEntries(Object.entries(sample).map(([key, value]) => [key, blank(value)]));
}

// Draws an input for every word of a value, lists can grow and shrink
function Field({ name, value, words, onChange }: { name: string; value: Json; words: Words; onChange: (value: Json) => void }) {
  if (typeof value === "boolean") {
    return null;
  }

  if (typeof value === "string") {
    const long = value.length > 70 || value.includes("\n");

    return (
      <label className={styles.field}>
        <span>{labelOf(words, name)}</span>
        {long ? <textarea rows={3} value={value} onChange={(event) => onChange(event.target.value)} /> : <input value={value} onChange={(event) => onChange(event.target.value)} />}
      </label>
    );
  }

  if (Array.isArray(value)) {
    const sample = value[0] ?? "";

    return (
      <fieldset className={styles.list}>
        <legend>{labelOf(words, name)}</legend>

        {value.map((item, index) => (
          <div key={index} className={typeof item === "string" ? styles.row : styles.item}>
            <Field name={typeof item === "string" ? `${index + 1}` : `${labelOf(words, name)} ${index + 1}`} value={item} words={words} onChange={(next) => onChange(value.map((old, position) => (position === index ? next : old)))} />
            <button className={styles.remove} type="button" aria-label={words.remove} title={words.remove} onClick={() => onChange(value.filter((_, position) => position !== index))}>
              ×
            </button>
          </div>
        ))}

        <button className={styles.add} type="button" onClick={() => onChange([...value, blank(sample)])}>
          + {words.add}
        </button>
      </fieldset>
    );
  }

  return (
    <div className={styles.group}>
      {name && <b>{labelOf(words, name)}</b>}
      {Object.entries(value).map(([key, inner]) => (
        <Field key={key} name={key} value={inner} words={words} onChange={(next) => onChange({ ...value, [key]: next })} />
      ))}
    </div>
  );
}

export function AdminPanel({ state }: { state: AdminState }) {
  const [tab, setTab] = useState<Tab>("site");
  const [settings, setSettings] = useState({ public: state.public, landing: state.landing, signIn: state.signIn, signUp: state.signUp, language: state.language });
  const [stored, setStored] = useState<StoredContent>((state.content ?? {}) as StoredContent);
  const [editing, setEditing] = useState<Language>(state.language);
  const [content, setContent] = useState<LandingContent>(() => landingContent(state.language, state.content));
  const [open, setOpen] = useState<SectionId | null>("hero");
  const [status, setStatus] = useState<"saving" | "saved" | "failed" | null>(null);
  const words = dictionaries[settings.language].admin;

  async function post(path: string, body: object) {
    setStatus("saving");

    try {
      const response = await fetch(`/api/admin/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Anteiku-Admin": state.adminPath },
        body: JSON.stringify(body),
      });

      setStatus(response.ok ? "saved" : "failed");

      return response.ok;
    } catch {
      setStatus("failed");
      return false;
    }
  }

  function switchLanguage(language: Language) {
    setEditing(language);
    setContent(landingContent(language, stored));
    setStatus(null);
  }

  function changeSection(id: SectionId, value: Json) {
    setContent({ ...content, [id]: value } as LandingContent);
    setStatus(null);
  }

  async function saveContent() {
    const next = { ...stored, [editing]: content };

    if (await post("content", { content: next })) {
      setStored(next);
    }
  }

  return (
    <div className={styles.page}>
      <header className={styles.header}>
        <Logo href="/dashboard" />
        <nav className={styles.tabs} aria-label={words.title}>
          <div className={styles.tabRail} style={{ "--index": tab === "site" ? 0 : 1 } as React.CSSProperties}>
            <i className={styles.tabThumb} aria-hidden="true" />
            {(["site", "landing"] as const).map((item) => (
              <button key={item} type="button" aria-pressed={tab === item} onClick={() => setTab(item)}>
                {item === "site" ? words.site : words.landing}
              </button>
            ))}
          </div>
        </nav>
        <Link className={styles.back} href="/dashboard">
          {dictionaries[settings.language].dashboard.games}
        </Link>
      </header>

      <main className={styles.main}>
        <h1 className={styles.title}>{words.title}</h1>
        <p className={styles.lead}>{words.text}</p>

        {/* A new key starts the pane again, it slides in from the side of its tab */}
        <div key={tab} className={`${styles.pane} ${tab === "site" ? styles.fromLeft : styles.fromRight}`}>
        {tab === "site" && (
          <section className={styles.card}>
            <h2>{words.access}</h2>
            <Segmented
              label={words.access}
              value={settings.public ? "public" : "local"}
              options={[
                { id: "local", label: words.local },
                { id: "public", label: words.public },
              ]}
              onChange={(value) => setSettings({ ...settings, public: value === "public" })}
            />

            {(
              [
                ["landing", words.landingSwitch, undefined],
                ["signIn", words.signIn, words.signInText],
                ["signUp", words.signUp, words.signUpText],
              ] as const
            ).map(([key, label, text]) => (
              <SwitchRow key={key} label={label} text={text} checked={settings[key]} onChange={(checked) => setSettings({ ...settings, [key]: checked })} />
            ))}

            <div className={styles.inline}>
              <b>{words.language}</b>
              <Segmented label={words.language} value={settings.language} options={languages} onChange={(language) => setSettings({ ...settings, language })} />
            </div>

            <div className={styles.address}>
              <b>{words.address}</b>
              <code>/{state.adminPath}</code>
            </div>

            <div className={styles.saveRow}>
              <button className="button" type="button" disabled={status === "saving"} onClick={() => void post("settings", settings)}>
                {status === "saving" ? words.saving : words.save}
              </button>
              <span key={status} className={styles.status} role="status">
                {status === "saved" ? words.saved : status === "failed" ? words.failed : ""}
              </span>
            </div>
          </section>
        )}

        {tab === "landing" && !settings.landing && <p className={styles.note}>{words.landingOff}</p>}

        {tab === "landing" && settings.landing && (
          <>
            <div className={styles.toolbar}>
              <div className={styles.inline}>
                <b>{words.editing}</b>
                <Segmented label={words.editing} value={editing} options={languages} onChange={switchLanguage} />
              </div>

              <span key={status} className={styles.status} role="status">
                {status === "saved" ? words.saved : status === "failed" ? words.failed : ""}
              </span>

              <button className="button" type="button" disabled={status === "saving"} onClick={() => void saveContent()}>
                {status === "saving" ? words.saving : words.save}
              </button>
            </div>

            <ol className={styles.sections}>
              {sectionOrder.map((id) => {
                const section = content[id];
                const expanded = open === id;

                return (
                  <li key={id} className={`${styles.section} ${section.visible ? "" : styles.off}`}>
                    <div className={styles.sectionHead}>
                      <button className={styles.expand} type="button" aria-expanded={expanded} onClick={() => setOpen(expanded ? null : id)}>
                        <i aria-hidden="true" />
                        {words.sections[id] ?? id}
                      </button>

                      <span className={styles.visibility}>{section.visible ? words.visible : words.hidden}</span>

                      <button
                        className={styles.toggle}
                        type="button"
                        role="switch"
                        aria-checked={section.visible}
                        aria-label={`${words.sections[id] ?? id}: ${words.visible}`}
                        onClick={() => changeSection(id, { ...section, visible: !section.visible } as Json)}
                      >
                        <i />
                      </button>
                    </div>

                    {/* The body stays in the page so its height can slide closed, a closed one can't be reached */}
                    <div className={`${styles.reveal} ${expanded ? styles.revealOpen : ""}`} inert={!expanded}>
                      <div className={styles.sectionBody}>
                        <Field name="" value={section as unknown as Json} words={words} onChange={(value) => changeSection(id, value)} />
                        <button className={styles.reset} type="button" onClick={() => changeSection(id, { ...defaultContent[editing][id], visible: section.visible } as unknown as Json)}>
                          {words.reset}
                        </button>
                      </div>
                    </div>
                  </li>
                );
              })}
            </ol>
          </>
        )}
        </div>
      </main>
    </div>
  );
}
