"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { Logo } from "@/components/logo";
import { Segmented } from "@/components/ui/segmented";
import { SwitchRow } from "@/components/ui/switch";
import { dictionaries, languages, type Dictionary, type Language } from "@/lib/i18n";
import { defaultContent, landingContent, sectionOrder, type LandingContent, type SectionId, type StoredContent } from "@/lib/landing";
import type { AdminState, NetworkState } from "@/lib/site-fetch";

import styles from "./admin.module.css";

type Tab = "setup" | "site" | "landing" | "network";

// The first words of a section, so a closed row still tells what it holds
function previewOf(value: Json): string {
  if (typeof value === "string") {
    return value;
  }

  if (Array.isArray(value)) {
    return value.length > 0 ? previewOf(value[0]) : "";
  }

  if (typeof value === "object") {
    for (const inner of Object.values(value)) {
      const text = previewOf(inner);

      if (text) {
        return text;
      }
    }
  }

  return "";
}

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
      <label className={`${styles.field} ${long ? styles.wide : ""}`}>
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

// The key, which a new node shows once, and every member this server heard of
function Network({ network: first, adminPath, words, language }: { network: NetworkState; adminPath: string; words: Words; language: Language }) {
  const [network, setNetwork] = useState(first);
  const [key, setKey] = useState(first.key);
  const [now, setNow] = useState(() => Date.now());

  // Gossip changes every second, the page asks again every few
  useEffect(() => {
    const timer = window.setInterval(async () => {
      try {
        const response = await fetch("/api/admin/network", { headers: { "X-Anteiku-Admin": adminPath }, cache: "no-store" });

        if (response.ok) {
          setNetwork((await response.json()) as NetworkState);
          setNow(Date.now());
        }
      } catch {
        // The last answer stays until the next one
      }
    }, 3000);

    return () => window.clearInterval(timer);
  }, [adminPath]);

  function ago(time: number) {
    const seconds = Math.max(0, Math.round((now - time) / 1000));
    const format = new Intl.RelativeTimeFormat(language, { numeric: "auto" });

    return seconds < 60 ? format.format(-seconds, "second") : seconds < 3600 ? format.format(-Math.round(seconds / 60), "minute") : format.format(-Math.round(seconds / 3600), "hour");
  }
  const [copied, setCopied] = useState(false);
  const [status, setStatus] = useState<"saving" | "failed" | null>(null);
  const [note, setNote] = useState<string | null>(null);

  // A node taken out never comes back under its name, the others get a new key of gossip that it never sees
  async function remove(name: string) {
    if (!window.confirm(words.removeConfirm.replace("{name}", name))) {
      return;
    }

    try {
      const response = await fetch("/api/admin/network/remove", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Anteiku-Admin": adminPath },
        body: JSON.stringify({ name }),
      });
      const body = (await response.json().catch(() => null)) as { games?: number } | null;

      if (response.ok) {
        setNetwork({ ...network, members: network.members.filter((member) => member.name !== name) });
        setNote(body?.games ? words.removedGames.replace("{count}", String(body.games)) : words.removed);
      } else {
        setNote(words.failed);
      }
    } catch {
      setNote(words.failed);
    }
  }

  async function rotate() {
    if (!window.confirm(words.rotateConfirm)) {
      return;
    }

    setStatus("saving");

    try {
      const response = await fetch("/api/admin/network/rotate", { method: "POST", headers: { "X-Anteiku-Admin": adminPath } });
      const body = (await response.json().catch(() => null)) as { key?: string } | null;

      if (response.ok && body?.key) {
        setKey(body.key);
        setCopied(false);
        setStatus(null);
      } else {
        setStatus("failed");
      }
    } catch {
      setStatus("failed");
    }
  }

  return (
    <>
      <section className={styles.card}>
        <h2>{words.key}</h2>
        <p className={styles.hint}>{words.keyText}</p>

        <div className={styles.key}>
          <code>{key}</code>
          <button className={styles.add} type="button" onClick={() => void navigator.clipboard.writeText(key).then(() => setCopied(true))}>
            {copied ? words.copied : words.copy}
          </button>
        </div>

        <div className={styles.saveRow}>
          <button className={styles.reset} type="button" disabled={status === "saving"} onClick={() => void rotate()}>
            {status === "saving" ? words.saving : words.rotate}
          </button>
          <span role="status">{status === "failed" ? words.failed : ""}</span>
        </div>
      </section>

      {network.format < network.newestFormat && (
        <p className={styles.behind} role="status">
          {words.behind
            .replace("{format}", String(network.format))
            .replace("{newest}", String(network.newestFormat))
            .replace(
              "{members}",
              network.members
                .filter((member) => (member.protocol?.[1] ?? 1) < network.newestFormat)
                .map((member) => member.name)
                .join(", "),
            )}
        </p>
      )}

      <h2 className={styles.subtitle}>{words.members}</h2>
      {note && (
        <p className={styles.hint} role="status">
          {note}
        </p>
      )}
      <ul className={styles.sections}>
        {network.members.map((member) => (
          <li key={member.name} className={`${styles.section} ${styles.member}`}>
            <div>
              <b>{member.name}</b>
              <small>
                {member.region ? `${member.region} · ` : ""}
                {member.name === network.name ? `${words.thisServer} · ` : ""}
                {words.joined} {new Date(member.joinedAt).toLocaleDateString(language)}
                {member.software ? ` · v${member.software}` : ""}
                {member.name !== network.name && member.lastSeen > 0 ? ` · ${words.heard} ${ago(member.lastSeen)}` : ""}
              </small>
              {member.status === "dead" && <small className={styles.problem}>{words.problem}</small>}
            </div>
            <span className={styles.badges}>
              <span className={styles.health} data-status={member.status}>
                {words.statuses[member.status] ?? member.status}
              </span>
              <span className={member.role === "main" ? styles.roleMain : styles.roleNode}>{words.roles[member.role] ?? member.role}</span>
              {member.name !== network.name && (
                <button className={styles.removeMember} type="button" onClick={() => void remove(member.name)}>
                  {words.remove}
                </button>
              )}
            </span>
          </li>
        ))}
      </ul>
    </>
  );
}

export function AdminPanel({ state, tab, network }: { state: AdminState; tab: Tab; network?: NetworkState }) {
  const [settings, setSettings] = useState({ public: state.public, landing: state.landing, signIn: state.signIn, signUp: state.signUp, language: state.language });
  const [stored, setStored] = useState<StoredContent>((state.content ?? {}) as StoredContent);
  const [editing, setEditing] = useState<Language>(state.language);
  const [content, setContent] = useState<LandingContent>(() => landingContent(state.language, state.content));
  const [open, setOpen] = useState<SectionId | null>(null);
  const [server, setServer] = useState({ region: state.region, name: state.nodeName });
  const [status, setStatus] = useState<"saving" | "saved" | "failed" | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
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

  // What the setup asked, the admin account stays as it is
  async function saveSetup() {
    setStatus("saving");
    setProblem(null);

    try {
      const response = await fetch("/api/admin/setup", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Anteiku-Admin": state.adminPath },
        body: JSON.stringify({ language: settings.language, public: settings.public, landing: settings.landing, region: server.region, name: server.name }),
      });
      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      setStatus(response.ok ? "saved" : "failed");
      setProblem(response.ok ? null : ((body?.error && words.setupErrors[body.error]) ?? null));
    } catch {
      setStatus("failed");
    }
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
        {/* Two pages, so moving between them gets the same transition as the rest of the site */}
        <nav className={styles.tabs} aria-label={words.title}>
          <Link href={`/${state.adminPath}/setup`} aria-current={tab === "setup" ? "page" : undefined}>
            {words.setup}
          </Link>
          <Link href={`/${state.adminPath}`} aria-current={tab === "site" ? "page" : undefined}>
            {words.site}
          </Link>
          <Link href={`/${state.adminPath}/landing`} aria-current={tab === "landing" ? "page" : undefined}>
            {words.landing}
          </Link>
          <Link href={`/${state.adminPath}/network`} aria-current={tab === "network" ? "page" : undefined}>
            {words.network}
          </Link>
        </nav>
        <Link className={styles.back} href="/dashboard">
          {dictionaries[settings.language].dashboard.games}
        </Link>
      </header>

      <main className={styles.main}>
        <h1 className={styles.title}>{tab === "network" ? words.network : tab === "setup" ? words.setup : words.title}</h1>
        <p className={styles.lead}>{tab === "network" ? words.networkText : tab === "setup" ? words.setupText : words.text}</p>

        {tab === "setup" && (
          <section className={styles.card}>
            <div className={styles.inline}>
              <b>{words.language}</b>
              <Segmented label={words.language} value={settings.language} options={languages} onChange={(language) => setSettings({ ...settings, language })} />
            </div>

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
            <SwitchRow label={words.landingSwitch} checked={settings.landing} onChange={(checked) => setSettings({ ...settings, landing: checked })} />

            <label className={styles.field}>
              <span>{words.region}</span>
              <input value={server.region} maxLength={40} onChange={(event) => setServer({ ...server, region: event.target.value })} />
              <small className={styles.hint}>{words.regionHint}</small>
            </label>

            <label className={styles.field}>
              <span>{words.serverName}</span>
              <input value={server.name} disabled={state.nameLocked} spellCheck={false} onChange={(event) => setServer({ ...server, name: event.target.value })} />
              <small className={styles.hint}>{state.nameLocked ? words.nameLocked : words.serverNameHint}</small>
            </label>

            <div className={styles.address}>
              <b>{words.role}</b>
              <p className={styles.hint}>{words.roleMain}</p>
            </div>

            <div className={styles.saveRow}>
              <button className="button" type="button" disabled={status === "saving"} onClick={() => void saveSetup()}>
                {status === "saving" ? words.saving : words.save}
              </button>
              <span role="status">{status === "saved" ? words.saved : status === "failed" ? (problem ?? words.failed) : ""}</span>
            </div>
          </section>
        )}

        {tab === "network" && network && <Network network={network} adminPath={state.adminPath} words={words} language={settings.language} />}

        {tab === "site" && (
          <section className={styles.card}>
            {(
              [
                ["signIn", words.signIn, words.signInText],
                ["signUp", words.signUp, words.signUpText],
              ] as const
            ).map(([key, label, text]) => (
              <SwitchRow key={key} label={label} text={text} checked={settings[key]} onChange={(checked) => setSettings({ ...settings, [key]: checked })} />
            ))}

            <div className={styles.address}>
              <b>{words.address}</b>
              <code>/{state.adminPath}</code>
            </div>

            <div className={styles.saveRow}>
              <button className="button" type="button" disabled={status === "saving"} onClick={() => void post("settings", settings)}>
                {status === "saving" ? words.saving : words.save}
              </button>
              <span role="status">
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

              <span role="status">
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
                const name = words.sections[id] ?? id;

                return (
                  <li key={id} className={`${styles.section} ${expanded ? styles.opened : ""}`}>
                    <div className={styles.sectionHead}>
                      <button className={styles.expand} type="button" aria-expanded={expanded} onClick={() => setOpen(expanded ? null : id)}>
                        <b>{name}</b>
                        <small>{section.visible ? previewOf(section as unknown as Json) : words.hidden}</small>
                      </button>

                      <button
                        className={styles.toggle}
                        type="button"
                        role="switch"
                        aria-checked={section.visible}
                        aria-label={`${name}: ${words.visible}`}
                        title={section.visible ? words.visible : words.hidden}
                        onClick={() => changeSection(id, { ...section, visible: !section.visible } as Json)}
                      >
                        <i />
                      </button>
                    </div>

                    {expanded && (
                      <div className={styles.sectionBody}>
                        <Field name="" value={section as unknown as Json} words={words} onChange={(value) => changeSection(id, value)} />
                        <button className={styles.reset} type="button" onClick={() => changeSection(id, { ...defaultContent[editing][id], visible: section.visible } as unknown as Json)}>
                          {words.reset}
                        </button>
                      </div>
                    )}
                  </li>
                );
              })}
            </ol>
          </>
        )}
      </main>
    </div>
  );
}
