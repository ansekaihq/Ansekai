"use client";

import { useCallback, useEffect, useState } from "react";

import { Segmented } from "@/components/ui/segmented";
import type { Dictionary, Language } from "@/lib/i18n";

import styles from "./incidents.module.css";

type Words = Dictionary["admin"]["incidentWords"];
type Kind = "outage" | "maintenance" | "notice";

export type Incident = {
  id: string;
  kind: Kind;
  cause: "" | "region_down" | "stopped"; // Set when the server opened it itself
  title: string;
  body: string;
  region: string;
  startedAt: string;
  endedAt: string | null;
};

type Draft = { id: string | null; kind: Kind; title: string; body: string; region: string; startedAt: string; endedAt: string };

// The value of a datetime-local field in the time of this browser, and back to a moment for the server
function localValue(iso: string) {
  const date = new Date(iso);

  return new Date(date.getTime() - date.getTimezoneOffset() * 60000).toISOString().slice(0, 16);
}

function isoValue(local: string) {
  return local ? new Date(local).toISOString() : "";
}

const empty = (): Draft => ({ id: null, kind: "outage", title: "", body: "", region: "", startedAt: localValue(new Date().toISOString()), endedAt: "" });

// What the server writes for an incident it opened itself, the admin can give it a title of its own
export function causeText(words: { regionDown: string; stopped: string }, incident: Pick<Incident, "cause" | "region">) {
  return incident.cause === "region_down" ? words.regionDown.replace("{region}", incident.region) : incident.cause === "stopped" ? words.stopped : "";
}

// Outages, maintenance and notices of the status of the landing, the ones the server opened itself only take words
export function Incidents({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const [incidents, setIncidents] = useState<Incident[] | null>(null);
  const [draft, setDraft] = useState<Draft>(empty);
  const [busy, setBusy] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);

  const load = useCallback(async () => {
    const response = await fetch("/api/admin/incidents", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

    if (!response.ok) {
      throw new Error(`Loading failed with ${response.status}`);
    }

    setIncidents(((await response.json()) as { incidents: Incident[] }).incidents);
  }, [adminPath]);

  useEffect(() => {
    const first = window.setTimeout(() => void load().catch(() => setProblem(words.errors.load ?? "")), 0);

    return () => window.clearTimeout(first);
  }, [load, words]);

  async function send(path: string, body: object) {
    setBusy(true);
    setProblem(null);

    try {
      const response = await fetch(`/api/admin/incidents/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(body),
      });

      if (!response.ok) {
        const answer = (await response.json().catch(() => null)) as { error?: string } | null;

        setProblem(words.errors[answer?.error ?? ""] ?? words.errors.failed ?? "");
        return false;
      }

      await load();
      return true;
    } catch {
      setProblem(words.errors.failed ?? "");
      return false;
    } finally {
      setBusy(false);
    }
  }

  async function save() {
    const saved = await send("save", {
      ...(draft.id ? { id: draft.id } : {}),
      kind: draft.kind,
      title: draft.title,
      body: draft.body,
      region: draft.region,
      startedAt: isoValue(draft.startedAt),
      endedAt: draft.endedAt ? isoValue(draft.endedAt) : null,
    });

    if (saved) {
      setDraft(empty());
    }
  }

  const when = (iso: string) => new Date(iso).toLocaleString(language === "tr" ? "tr-TR" : "en-US", { day: "numeric", month: "short", hour: "2-digit", minute: "2-digit" });
  const editing = incidents?.find((incident) => incident.id === draft.id);
  const automatic = Boolean(editing?.cause);

  return (
    <>
      <section className={styles.card}>
        <h2>{draft.id ? words.edit : words.new}</h2>

        <Segmented
          label={words.kind}
          value={draft.kind}
          options={(["outage", "maintenance", "notice"] as const).map((id) => ({ id, label: words.kinds[id] }))}
          onChange={(kind) => !automatic && setDraft({ ...draft, kind })}
        />

        <label className={styles.field}>
          <span>{words.title}</span>
          <input value={draft.title} maxLength={120} placeholder={editing ? causeText(words, editing) : ""} onChange={(event) => setDraft({ ...draft, title: event.target.value })} />
        </label>

        <label className={styles.field}>
          <span>{words.body}</span>
          <textarea value={draft.body} maxLength={4000} rows={3} onChange={(event) => setDraft({ ...draft, body: event.target.value })} />
        </label>

        <div className={styles.row}>
          <label className={styles.field}>
            <span>{words.region}</span>
            <input value={draft.region} maxLength={80} disabled={automatic} placeholder={words.everywhere} onChange={(event) => setDraft({ ...draft, region: event.target.value })} />
          </label>

          <label className={styles.field}>
            <span>{words.started}</span>
            <input type="datetime-local" value={draft.startedAt} disabled={automatic} onChange={(event) => setDraft({ ...draft, startedAt: event.target.value })} />
          </label>

          <label className={styles.field}>
            <span>{words.ended}</span>
            <input type="datetime-local" value={draft.endedAt} disabled={automatic} onChange={(event) => setDraft({ ...draft, endedAt: event.target.value })} />
          </label>
        </div>

        <p className={styles.hint}>{automatic ? words.automaticHint : words.endedHint}</p>

        <div className={styles.actions}>
          <button className="button" type="button" disabled={busy} onClick={() => void save()}>
            {draft.id ? words.update : words.add}
          </button>
          {draft.id && (
            <button className={styles.plain} type="button" onClick={() => setDraft(empty())}>
              {words.cancel}
            </button>
          )}
          {problem && (
            <span className={styles.problem} role="alert">
              {problem}
            </span>
          )}
        </div>
      </section>

      <section className={styles.card}>
        <h2>{words.list}</h2>

        {incidents?.length === 0 && <p className={styles.hint}>{words.none}</p>}

        <ul className={styles.list}>
          {incidents?.map((incident) => (
            <li key={incident.id} className={styles.item}>
              <div className={styles.head}>
                <span className={styles.kind} data-kind={incident.kind}>
                  {words.kinds[incident.kind]}
                </span>
                {!incident.endedAt && <span className={styles.open}>{words.ongoing}</span>}
                {incident.cause && <span className={styles.auto}>{words.automatic}</span>}
              </div>

              <b>{incident.title || causeText(words, incident)}</b>
              {incident.body && <p>{incident.body}</p>}
              <small>
                {[incident.region, `${when(incident.startedAt)} – ${incident.endedAt ? when(incident.endedAt) : words.now}`].filter(Boolean).join(" · ")}
              </small>

              <div className={styles.actions}>
                <button
                  className={styles.plain}
                  type="button"
                  onClick={() =>
                    setDraft({
                      id: incident.id,
                      kind: incident.kind,
                      title: incident.title,
                      body: incident.body,
                      region: incident.region,
                      startedAt: localValue(incident.startedAt),
                      endedAt: incident.endedAt ? localValue(incident.endedAt) : "",
                    })
                  }
                >
                  {words.editOne}
                </button>
                {!incident.endedAt && (
                  <button className={styles.plain} type="button" disabled={busy} onClick={() => void send("close", { id: incident.id })}>
                    {words.close}
                  </button>
                )}
                <button className={styles.danger} type="button" disabled={busy} onClick={() => void send("delete", { id: incident.id })}>
                  {words.remove}
                </button>
              </div>
            </li>
          ))}
        </ul>
      </section>
    </>
  );
}
