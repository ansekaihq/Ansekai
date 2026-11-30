"use client";

import { useEffect, useState, type FormEvent } from "react";

import type { dictionaries } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

type Alerts = { email: boolean; telegram: boolean; telegramChat: string; discord: boolean; problems: { title: string; detail: string }[] };

// Where the problems of the servers go: the email of the admins, a Telegram chat, a Discord channel; secrets are only written, never shown
export function AdminAlerts({ words, adminPath }: { words: Words; adminPath: string }) {
  const [alerts, setAlerts] = useState<Alerts | null>(null);
  const [email, setEmail] = useState(true);
  const [token, setToken] = useState("");
  const [chat, setChat] = useState("");
  const [webhook, setWebhook] = useState("");
  const [status, setStatus] = useState("");
  const [problem, setProblem] = useState(false);
  const headers = { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath };

  useEffect(() => {
    void fetch("/api/admin/alerts", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: Alerts | null) => {
        if (body) {
          setAlerts(body);
          setEmail(body.email);
          setChat(body.telegramChat);
        }
      });
  }, [adminPath]);

  async function post(path: string, body: object) {
    const response = await fetch(path, { method: "POST", headers, body: JSON.stringify(body) });
    const answer = (await response.json().catch(() => ({}))) as Alerts & { error?: string; sent?: Record<string, boolean> };

    return { ok: response.ok, answer };
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setStatus(words.saving);
    setProblem(false);

    // A secret field left empty keeps what is there, the remove buttons take it away
    const body: Record<string, unknown> = { email, telegramChat: chat };

    if (token) body.telegramToken = token;
    if (webhook) body.discordWebhook = webhook;

    try {
      const { ok, answer } = await post("/api/admin/alerts", body);
      const errors: Record<string, string> = {
        invalid_telegram_token: words.alertsBadToken,
        invalid_telegram_chat: words.alertsBadChat,
        invalid_discord_webhook: words.alertsBadWebhook,
      };

      if (ok) {
        setAlerts(answer);
        setToken("");
        setWebhook("");
        setStatus(words.saved);
      } else {
        setStatus(errors[answer.error ?? ""] ?? words.failed);
        setProblem(true);
      }
    } catch {
      setStatus(words.failed);
      setProblem(true);
    }
  }

  async function remove(field: "telegramToken" | "discordWebhook") {
    const { ok, answer } = await post("/api/admin/alerts", { [field]: "" });

    if (ok) {
      setAlerts(answer);
    }
  }

  async function test() {
    setStatus(words.alertsSending);
    setProblem(false);

    try {
      const { ok, answer } = await post("/api/admin/alerts/test", {});
      const sent = answer.sent ?? {};
      const names: Record<string, string> = { email: words.alertsEmail, telegram: "Telegram", discord: "Discord" };
      const parts = Object.entries(sent).map(([channel, done]) => `${names[channel] ?? channel}: ${done ? "✓" : "✗"}`);

      setStatus(ok && parts.length > 0 ? parts.join(" · ") : words.alertsNone);
      setProblem(!ok || parts.length === 0 || Object.values(sent).some((done) => !done));
    } catch {
      setStatus(words.failed);
      setProblem(true);
    }
  }

  if (!alerts) {
    return null;
  }

  return (
    <form className={styles.card} onSubmit={save}>
      <h2>{words.alerts}</h2>
      <p className={styles.hint}>{words.alertsText}</p>

      {alerts.problems.length > 0 && (
        <ul className={styles.problem}>
          {alerts.problems.map((item) => (
            <li key={item.title}>
              <b>{item.title}</b> {item.detail}
            </li>
          ))}
        </ul>
      )}

      <label className={styles.field}>
        <span>
          <input type="checkbox" checked={email} onChange={(event) => setEmail(event.target.checked)} /> {words.alertsEmail}
        </span>
        <small className={styles.hint}>{words.alertsEmailHint}</small>
      </label>

      <label className={styles.field}>
        <span>{words.alertsTelegramToken}</span>
        <input type="password" autoComplete="off" value={token} placeholder={alerts.telegram ? words.alertsSet : "123456789:AA..."} onChange={(event) => setToken(event.target.value)} />
        <small className={styles.hint}>
          {words.alertsTelegramHint}
          {alerts.telegram && (
            <>
              {" "}
              <button type="button" className={styles.link} onClick={() => void remove("telegramToken")}>
                {words.alertsRemove}
              </button>
            </>
          )}
        </small>
      </label>

      <label className={styles.field}>
        <span>{words.alertsTelegramChat}</span>
        <input value={chat} placeholder="-1001234567890" onChange={(event) => setChat(event.target.value)} />
      </label>

      <label className={styles.field}>
        <span>{words.alertsDiscord}</span>
        <input type="password" autoComplete="off" value={webhook} placeholder={alerts.discord ? words.alertsSet : "https://discord.com/api/webhooks/..."} onChange={(event) => setWebhook(event.target.value)} />
        <small className={styles.hint}>
          {words.alertsDiscordHint}
          {alerts.discord && (
            <>
              {" "}
              <button type="button" className={styles.link} onClick={() => void remove("discordWebhook")}>
                {words.alertsRemove}
              </button>
            </>
          )}
        </small>
      </label>

      <div className={styles.saveRow}>
        <button className="button" type="submit">
          {words.save}
        </button>
        <button className="button" type="button" onClick={() => void test()}>
          {words.alertsTest}
        </button>
        <span role={problem ? "alert" : "status"} className={problem ? styles.problem : undefined}>
          {status}
        </span>
      </div>
    </form>
  );
}
