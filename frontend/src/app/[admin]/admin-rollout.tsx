"use client";

import { useEffect, useState, type FormEvent } from "react";

import type { dictionaries, Language } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

type RolloutMember = {
  name: string;
  state: string;
  progress: string;
  message: string;
  askedAt: number;
  finishedAt: number;
  software: string;
  status: string;
  update: { deadline: number; rooms: number } | null;
};

type Rollout = {
  sequence: number;
  version: string;
  state: string;
  wave: number;
  canaryMinutes: number;
  startedAt: number;
  finishedAt: number;
  members: RolloutMember[];
};

// Every release the main signs goes to the nodes by itself, the admin pauses it, tries a failed node again or skips one
export function AdminRollout({ words, adminPath, language }: { words: Words; adminPath: string; language: Language }) {
  const [rollout, setRollout] = useState<Rollout | null | undefined>(undefined);
  const [wave, setWave] = useState("");
  const [canary, setCanary] = useState("");
  const [status, setStatus] = useState("");
  const [now, setNow] = useState(() => Date.now());

  // A rollout goes on for hours or days, the page asks every few seconds like the members do
  useEffect(() => {
    async function load() {
      try {
        const response = await fetch("/api/admin/network/rollout", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

        if (response.ok) {
          const found = ((await response.json()) as { rollout: Rollout | null }).rollout;

          setRollout(found);
          setNow(Date.now());

          // The fields start from what the rollout has, the admin's typing isn't overwritten by the next answer
          if (found) {
            setWave((current) => current || String(found.wave));
            setCanary((current) => current || String(found.canaryMinutes));
          }
        }
      } catch {
        // The last answer stays until the next one
      }
    }

    void load();
    const timer = window.setInterval(() => void load(), 3000);

    return () => window.clearInterval(timer);
  }, [adminPath]);

  async function change(body: object) {
    setStatus("");

    try {
      const response = await fetch("/api/admin/network/rollout", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(body),
      });
      const answer = (await response.json().catch(() => null)) as { rollout?: Rollout } | null;

      if (response.ok && answer?.rollout) {
        setRollout(answer.rollout);
        return true;
      }
    } catch {
      // Told below
    }

    setStatus(words.failed);
    return false;
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (await change({ action: "settings", wave: Number(wave), canaryMinutes: Number(canary) })) {
      setStatus(words.saved);
    }
  }

  function time(value: number) {
    return new Date(value).toLocaleString(language, { dateStyle: "short", timeStyle: "short" });
  }

  if (rollout === undefined) {
    return null;
  }

  if (rollout === null) {
    return (
      <section className={styles.card}>
        <h2>{words.rollout}</h2>
        <p className={styles.hint}>{words.rolloutText}</p>
        <p className={styles.hint}>{words.rolloutNone}</p>
      </section>
    );
  }

  const open = rollout.state === "running" || rollout.state === "paused" || rollout.state === "failed";
  const firstDone = Math.min(...rollout.members.filter((member) => member.state === "done").map((member) => member.finishedAt));
  const othersAt = Number.isFinite(firstDone) ? firstDone + rollout.canaryMinutes * 60000 : 0;
  const othersWait = rollout.state === "running" && othersAt > now && rollout.members.some((member) => member.state === "waiting");

  return (
    <section className={styles.membersCard}>
      <h2>{words.rollout}</h2>
      <p className={styles.hint}>{words.rolloutText}</p>

      <p className={styles.rolloutLine}>
        <b>{words.rolloutRelease.replace("{version}", rollout.version).replace("{sequence}", String(rollout.sequence))}</b>
        {` · ${words.rolloutStates[rollout.state] ?? rollout.state} · ${words.rolloutStarted.replace("{time}", time(rollout.startedAt))}`}
        {othersWait ? ` · ${words.rolloutOthers.replace("{time}", time(othersAt))}` : ""}
      </p>

      {open && (
        <form className={styles.saveRow} onSubmit={save}>
          <label className={styles.field}>
            <span>{words.rolloutWave}</span>
            <input type="number" min={1} max={50} value={wave} onChange={(event) => setWave(event.target.value)} />
          </label>
          <label className={styles.field}>
            <span>{words.rolloutCanary}</span>
            <input type="number" min={0} max={10080} value={canary} onChange={(event) => setCanary(event.target.value)} />
          </label>
          <button className={styles.add} type="submit">
            {words.save}
          </button>
          {rollout.state !== "failed" && (
            <button className={styles.reset} type="button" onClick={() => void change({ action: rollout.state === "paused" ? "resume" : "pause" })}>
              {rollout.state === "paused" ? words.rolloutResume : words.rolloutPause}
            </button>
          )}
          <span role="status">{status}</span>
        </form>
      )}

      <ul className={styles.sections}>
        {rollout.members.map((member) => (
          <li key={member.name} className={`${styles.section} ${styles.member}`}>
            <div>
              <b>{member.name}</b>
              <small>
                {words.rolloutMember[member.state] ?? member.state}
                {member.state === "asked" && member.progress ? ` · ${words.rolloutProgress[member.progress] ?? member.progress}` : ""}
                {member.state === "done" && member.finishedAt > 0 ? ` · ${time(member.finishedAt)}` : ""}
                {member.software ? ` · v${member.software}` : ""}
              </small>
              {member.message && <small className={member.state === "failed" ? styles.problem : undefined}>{words.rolloutMessages[member.message] ?? member.message}</small>}
              {member.state === "asked" && member.update && (
                <small className={styles.updating}>
                  {words.updating.replace("{rooms}", String(member.update.rooms)).replace("{time}", time(member.update.deadline))}
                </small>
              )}
            </div>
            <span className={styles.badges}>
              <span className={styles.health} data-status={member.status}>
                {words.statuses[member.status] ?? member.status}
              </span>
              {open && member.state === "failed" && (
                <button className={styles.removeMember} type="button" onClick={() => void change({ action: "retry", name: member.name })}>
                  {words.rolloutRetry}
                </button>
              )}
              {open && (member.state === "waiting" || member.state === "asked" || member.state === "failed") && (
                <button className={styles.removeMember} type="button" onClick={() => void change({ action: "skip", name: member.name })}>
                  {words.rolloutSkip}
                </button>
              )}
            </span>
          </li>
        ))}
      </ul>
    </section>
  );
}
