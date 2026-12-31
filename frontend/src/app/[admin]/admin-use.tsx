"use client";

import { useEffect, useState } from "react";

import { bytes } from "@/lib/format";
import type { Dictionary, Language } from "@/lib/i18n";

import { useAdmin } from "./admin-calls";
import styles from "./admin.module.css";

type Words = Dictionary["admin"];

type Account = { id: string; email: string; username: string };
type ServerUse = { name: string; here: boolean; toldAt: number; countsFrom: number }; // Milliseconds since 1970, 0 for never
type Apart = { server: string; account: Account; kind: string; dollars: number; bytes: number; since: number }; // The kind is "saves" or a month like 2026-12
type Over = { account: Account; plan: string; kept: number; limit: number; servers: { name: string; bytes: number }[] };
type Use = { overMain: boolean; payments: boolean; servers: ServerUse[]; apart: Apart[]; over: Over[]; overCount: number };

function nameOf(account: Account) {
  return account.email || account.username || account.id;
}

// What accounts use on the servers: since when each one counts, what waits because a server tells more than it should, and who keeps more than the plan has
export function ServerUseCard({ software, words, language }: { software: Record<string, string>; words: Words; language: Language }) {
  const admin = useAdmin();
  const [use, setUse] = useState<Use | null>(null);
  const [asked, setAsked] = useState(0);
  const [pending, setPending] = useState(false);
  const [note, setNote] = useState<string | null>(null);

  useEffect(() => {
    let gone = false;

    // The last answer stays until the next one
    async function ask(read = admin.get) {
      const { ok, body } = await read<Use>("/api/admin/network/usage");

      if (ok && body && !gone) {
        setUse(body);
      }
    }

    void ask();

    const timer = window.setInterval(() => void ask(admin.poll), 15000);

    return () => {
      gone = true;
      window.clearInterval(timer);
    };
  }, [admin, asked]);

  if (!use) {
    return null;
  }

  const text = words.use;
  const others = use.overMain && use.servers.length > 1;

  // A server alone with everybody inside the plan has nothing to say here
  if (!others && use.apart.length === 0 && use.over.length === 0) {
    return null;
  }

  const day = (time: number) => new Date(time).toLocaleString(language, { dateStyle: "medium", timeStyle: "short" });
  const own = software[use.servers.find((server) => server.here)?.name ?? ""];

  function stateOf(server: ServerUse) {
    if (server.here) {
      return text.here;
    }

    if (server.toldAt === 0) {
      return software[server.name] && software[server.name] !== own ? text.older.replace("{version}", software[server.name]) : text.nothing;
    }

    const heard = text.heard.replace("{time}", day(server.toldAt));

    if (!use?.payments) {
      return heard;
    }

    return server.countsFrom > 0 ? `${text.since.replace("{time}", day(server.countsFrom))} ${heard}` : text.soon;
  }

  async function decide(row: Apart, through: boolean) {
    setPending(true);
    setNote(null);

    const answer = await admin.post("/api/admin/network/usage/decide", { server: row.server, account: row.account.id, kind: row.kind, dollars: row.dollars, through });

    setPending(false);

    if (!answer.cancelled) {
      setNote(answer.ok ? (through ? text.wentThrough : text.thrownAway) : answer.body?.error === "use_changed" ? text.changed : answer.status === 404 ? text.gone : words.failed);
      setAsked((count) => count + 1);
    }
  }

  return (
    <section className={styles.card}>
      <h2>{text.title}</h2>
      <p className={styles.hint}>{others ? text.text : text.textAlone}</p>

      {note && (
        <p className={styles.hint} role="status">
          {note}
        </p>
      )}

      {use.apart.length > 0 && (
        <ul className={styles.openCodes}>
          {use.apart.map((row) => (
            <li key={`${row.server} ${row.account.id} ${row.kind}`} className={styles.useRow}>
              <span>
                <b>{text.more.replace("{name}", row.server)}</b>
                <small>
                  {(row.kind === "saves" ? text.moreSaves : text.moreMonth)
                    .replace("{account}", nameOf(row.account))
                    .replace("{amount}", row.kind === "saves" ? bytes(row.bytes) : `$${row.dollars.toFixed(2)}`)
                    .replace("{month}", row.kind)
                    .replace("{time}", day(row.since))}
                </small>
              </span>
              <span className={styles.badges}>
                <button className={styles.reset} type="button" disabled={pending} onClick={() => void decide(row, true)}>
                  {text.through}
                </button>
                <button className={styles.removeMember} type="button" disabled={pending} onClick={() => void decide(row, false)}>
                  {text.away}
                </button>
              </span>
            </li>
          ))}
        </ul>
      )}

      {others && (
        <ul className={styles.openCodes}>
          {use.servers.map((server) => (
            <li key={server.name} className={styles.useRow}>
              <span>
                <b>{server.name}</b>
                <small>{stateOf(server)}</small>
              </span>
            </li>
          ))}
        </ul>
      )}

      {use.over.length > 0 && (
        <>
          <h3 className={styles.useHead}>{text.over}</h3>
          <p className={styles.hint}>{text.overText}</p>
          <ul className={styles.openCodes}>
            {use.over.map((row) => (
              <li key={row.account.id} className={styles.useRow}>
                <span>
                  <b>{nameOf(row.account)}</b>
                  <small>
                    {text.overRow.replace("{kept}", bytes(row.kept)).replace("{limit}", bytes(row.limit)).replace("{plan}", row.plan)}
                    {row.servers.length > 1 ? ` · ${row.servers.map((server) => `${server.name} ${bytes(server.bytes)}`).join(", ")}` : ""}
                  </small>
                </span>
              </li>
            ))}
          </ul>
          {use.overCount > use.over.length && <p className={styles.hint}>{text.overMore.replace("{count}", String(use.overCount - use.over.length))}</p>}
        </>
      )}
    </section>
  );
}
