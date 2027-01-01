"use client";

import { useEffect, useState } from "react";

import type { Dictionary, Language } from "@/lib/i18n";

import { useAdmin } from "./admin-calls";
import styles from "./admin.module.css";

type Words = Dictionary["admin"];

type Line = { kind: string; id?: string; server?: string; servers?: string[]; email?: string; name?: string; what?: string; plan?: string; cents?: number; count?: number };
type Part = { part: "start" | "events" | "charges" | "games" | "server" | "back"; server: string; done: boolean; problem: string; lines: Line[]; copyAt: number | null; at: number }; // Seconds
type Apart = { id: string; server: string; email: string; status: string; plan: string; theirs: { status?: string; statusUntil?: number; statusReason?: string; limit?: number; plan?: string } };
type Office = { number: number; madeAt: number | null; copyAt: number | null; held: boolean; parts: Part[]; apart: Apart[]; unaware: string[] };

const quietLines = new Set(["number", "keys", "held", "before", "older_database"]); // Said once in the line above, or nothing to look at

function dollars(cents: number) {
  return `$${(cents / 100).toFixed(2)}`;
}

// What a main looks up once it came back out of a copy: what Paddle and the other servers know of the time since, and what only the admin can decide
export function OfficeCard({ words, language }: { words: Words; language: Language }) {
  const admin = useAdmin();
  const [office, setOffice] = useState<Office | null>(null);
  const [asked, setAsked] = useState(0);
  const [pending, setPending] = useState(false);
  const [note, setNote] = useState<string | null>(null);

  useEffect(() => {
    let gone = false;

    // The last answer stays until the next one
    async function ask(read = admin.get) {
      const { ok, body } = await read<Office>("/api/admin/network/office");

      if (ok && body && !gone) {
        setOffice(body);
      }
    }

    void ask();

    const timer = window.setInterval(() => void ask(admin.poll), 10000);

    return () => {
      gone = true;
      window.clearInterval(timer);
    };
  }, [admin, asked]);

  if (!office) {
    return null;
  }

  const parts = office.parts.filter((part) => part.part !== "back" || !part.done || part.lines.length > 0);

  // A main that never came back has nothing to say here
  if (parts.length === 0 && office.apart.length === 0 && office.unaware.length === 0) {
    return null;
  }

  const text = words.office;
  const day = (seconds: number) => new Date(seconds * 1000).toLocaleString(language, { dateStyle: "medium", timeStyle: "short" });
  const own = parts.some((part) => part.part !== "back");
  const older = parts.some((part) => part.lines.some((line) => part.part === "start" && line.kind === "older_database"));
  const unclear = parts.some((part) => part.problem === "unclear");
  const waits = parts.some((part) => !part.done) || office.apart.length > 0 || office.held;

  // Names and words of other servers go in as they are, a dollar sign in one is no pattern
  function fill(sentence: string, line: Line) {
    return sentence
      .replace("{count}", () => String(line.count ?? 0))
      .replace("{email}", () => line.email || text.nobody)
      .replace("{amount}", () => dollars(line.cents ?? 0))
      .replace("{name}", () => line.name || line.id || "")
      .replace("{server}", () => line.server ?? "")
      .replace("{servers}", () => (line.servers ?? []).join(", "))
      .replace("{what}", () => line.what ?? "")
      .replace("{plan}", () => line.plan ?? "")
      .replace("{id}", () => line.id ?? "");
  }

  async function change(body: object) {
    setPending(true);
    setNote(null);

    const answer = await admin.post("/api/admin/network/office", body);

    setPending(false);

    if (!answer.cancelled) {
      setNote(answer.ok ? null : answer.body?.error === "still_waiting" ? text.stillWaiting : words.failed);
      setAsked((count) => count + 1);
    }
  }

  function differences(row: Apart) {
    const { status, statusUntil, statusReason, limit, plan } = row.theirs;

    return [
      status && (statusUntil ? text.apartUntil : text.apartHeld).replace("{status}", text.statuses[status] ?? status).replace("{time}", statusUntil ? day(statusUntil) : ""),
      status && statusReason,
      limit !== undefined && text.apartLimit.replace("{amount}", dollars(limit)),
      plan && text.apartPlan.replace("{plan}", () => plan).replace("{here}", () => row.plan),
    ].filter(Boolean);
  }

  return (
    <section className={styles.card}>
      <h2>{own ? text.title : text.titleOther}</h2>
      {own && (
        <p className={styles.hint}>
          {(older ? text.older : text.text).replace("{time}", office.copyAt ? day(office.copyAt) : "")}
          {office.number > 1 ? ` ${text.number.replace("{number}", String(office.number))}` : ""}
        </p>
      )}
      {own && (
        <p className={office.held ? styles.behind : styles.hint} role="status">
          {office.held ? (unclear ? text.unclear : text.held) : text.released}
        </p>
      )}
      {office.unaware.length > 0 && <p className={styles.behind}>{text.unaware.replace("{names}", () => office.unaware.join(", "))}</p>}
      {note && (
        <p className={styles.hint} role="status">
          {note}
        </p>
      )}

      <ul className={styles.openCodes}>
        {parts.map((part) => {
          const lines = part.lines.filter((line) => !quietLines.has(line.kind) && text.lines[line.kind]);

          return (
            <li key={`${part.part} ${part.server}`} className={styles.useRow}>
              <span>
                <b>{text.parts[part.part].replace("{name}", () => part.server).replace("{time}", part.copyAt ? day(part.copyAt) : "")}</b>
                <small>
                  {part.done ? text.done.replace("{time}", day(part.at)) : text.waits}
                  {part.problem && part.problem !== "unclear" ? ` ${text.problems[part.problem] ?? part.problem}` : ""}
                </small>
                {lines.map((line, index) => (
                  <small key={`${line.kind} ${line.id ?? index}`}>
                    {fill(text.lines[line.kind], line)}
                    {line.kind === "left" && line.id && (
                      <>
                        {" "}
                        <button className={styles.removeMember} type="button" disabled={pending} onClick={() => void change({ action: "send", id: line.id })}>
                          {text.send}
                        </button>
                      </>
                    )}
                  </small>
                ))}
              </span>
            </li>
          );
        })}
      </ul>

      {office.apart.length > 0 && (
        <>
          <h3 className={styles.useHead}>{text.apart}</h3>
          <p className={styles.hint}>{text.apartText}</p>
          <ul className={styles.openCodes}>
            {office.apart.map((row) => (
              <li key={`${row.id} ${row.server}`} className={styles.useRow}>
                <span>
                  <b>{row.email}</b>
                  <small>{`${row.server}: ${differences(row).join(" · ")}`}</small>
                </span>
                <span className={styles.badges}>
                  {(row.theirs.status || row.theirs.limit !== undefined) && (
                    <button className={styles.reset} type="button" disabled={pending} onClick={() => void change({ action: "theirs", id: row.id })}>
                      {text.theirs}
                    </button>
                  )}
                  <button className={styles.removeMember} type="button" disabled={pending} onClick={() => void change({ action: "ours", id: row.id })}>
                    {text.ours}
                  </button>
                </span>
              </li>
            ))}
          </ul>
          {/* A server in wrong hands may hold everybody, nobody presses a hundred times */}
          {[...new Set(office.apart.map((row) => row.server))]
            .filter((server) => office.apart.filter((row) => row.server === server).length > 5)
            .map((server) => (
              <div key={server} className={styles.saveRow}>
                <button className={styles.reset} type="button" disabled={pending} onClick={() => void change({ action: "ours", server })}>
                  {text.allOurs.replace("{name}", () => server)}
                </button>
              </div>
            ))}
        </>
      )}

      {own && (
        <div className={styles.saveRow}>
          <button className={styles.reset} type="button" disabled={pending} onClick={() => void change({ action: "again" })}>
            {text.again}
          </button>
          {office.held && parts.every((part) => part.done || (part.part !== "events" && part.part !== "charges")) && (
            <button className={styles.reset} type="button" disabled={pending} onClick={() => void change({ action: "charge" })}>
              {text.charge}
            </button>
          )}
          {!waits && (
            <button className={styles.reset} type="button" disabled={pending} onClick={() => void change({ action: "close" })}>
              {text.close}
            </button>
          )}
        </div>
      )}
    </section>
  );
}
