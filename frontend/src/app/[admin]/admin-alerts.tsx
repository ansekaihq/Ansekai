"use client";

import { useEffect, useState, type FormEvent } from "react";

import { SwitchRow } from "@/components/ui/switch";
import type { dictionaries } from "@/lib/i18n";

import { useAdmin } from "./admin-calls";
import styles from "./forms.module.css";
import { Said, Tag, WaitingCard } from "./forms";

type Words = (typeof dictionaries)["en"]["admin"];

type Alerts = { email: boolean; telegram: boolean; telegramChat: string; discord: boolean; problems: { title: string; detail: string }[] };

// Where the problems of the servers go: the email of the admins, a Telegram chat, a Discord channel; secrets are only written, never shown
export function AdminAlerts({ words }: { words: Words }) {
  const admin = useAdmin();
  const [alerts, setAlerts] = useState<Alerts | null>(null);
  const [email, setEmail] = useState(true);
  const [token, setToken] = useState("");
  const [chat, setChat] = useState("");
  const [webhook, setWebhook] = useState("");
  const [status, setStatus] = useState("");
  const [problem, setProblem] = useState(false);
  const [arrived, setArrived] = useState<[string, boolean][]>([]); // What came of the last test, a line for each channel
  const [missing, setMissing] = useState(false);

  useEffect(() => {
    void admin.get<Alerts>("/api/admin/alerts").then(({ ok, body }) => {
      if (ok && body) {
        setAlerts(body);
        setEmail(body.email);
        setChat(body.telegramChat);
      } else {
        setMissing(true);
      }
    });
  }, [admin]);

  // The answer to a change is the whole of it again. What was typed stays when it was refused or not confirmed
  async function change(body: object) {
    setStatus(words.saving);
    setProblem(false);
    setArrived([]);

    const answer = await admin.post<Alerts>("/api/admin/alerts", body);
    const errors: Record<string, string> = {
      invalid_telegram_token: words.alertsBadToken,
      invalid_telegram_chat: words.alertsBadChat,
      invalid_discord_webhook: words.alertsBadWebhook,
    };

    if (answer.ok && answer.body) {
      setAlerts(answer.body);
      setStatus(words.saved);
      return true;
    }

    setStatus(answer.cancelled ? "" : (errors[answer.body?.error ?? ""] ?? words.failed));
    setProblem(!answer.cancelled);
    return false;
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    // A secret field left empty keeps what is there, the remove buttons take it away
    if (await change({ email, telegramChat: chat, ...(token ? { telegramToken: token } : {}), ...(webhook ? { discordWebhook: webhook } : {}) })) {
      setToken("");
      setWebhook("");
    }
  }

  async function test() {
    setStatus(words.alertsSending);
    setProblem(false);
    setArrived([]);

    const answer = await admin.post<{ sent?: Record<string, boolean> }>("/api/admin/alerts/test");
    const names: Record<string, string> = { email: words.alertsEmail, telegram: "Telegram", discord: "Discord" };
    const sent = Object.entries(answer.body?.sent ?? {}).map(([channel, done]): [string, boolean] => [names[channel] ?? channel, done]);

    setArrived(sent);
    setStatus(answer.cancelled || sent.length > 0 ? "" : answer.ok ? words.alertsNone : words.failed);
    setProblem(!answer.cancelled && sent.length === 0);
  }

  if (!alerts) {
    return <WaitingCard title={words.alerts} failed={missing} words={words} />;
  }

  const removeButton = (field: "telegramToken" | "discordWebhook") => (
    <>
      {" "}
      <button type="button" className={styles.link} onClick={() => void change({ [field]: "" })}>
        {words.alertsRemove}
      </button>
    </>
  );

  return (
    <form className={styles.card} onSubmit={save}>
      <h2>{words.alerts}</h2>
      <p className={styles.soft}>{words.alertsText}</p>

      {alerts.problems.length > 0 && (
        <ul className={styles.problem}>
          {alerts.problems.map((item) => (
            <li key={item.title}>
              <b>{item.title}</b> {item.detail}
            </li>
          ))}
        </ul>
      )}

      <SwitchRow label={words.alertsEmail} text={words.alertsEmailHint} checked={email} onChange={setEmail} />

      <div className={styles.two}>
        <label className={styles.field}>
          <span>{words.alertsTelegramToken}</span>
          <input type="password" autoComplete="off" value={token} placeholder={alerts.telegram ? words.alertsSet : "123456789:AA..."} onChange={(event) => setToken(event.target.value)} />
          <small>
            {words.alertsTelegramHint}
            {alerts.telegram && removeButton("telegramToken")}
          </small>
        </label>

        <label className={styles.field}>
          <span>{words.alertsTelegramChat}</span>
          <input value={chat} placeholder="-1001234567890" onChange={(event) => setChat(event.target.value)} />
        </label>
      </div>

      <label className={styles.field}>
        <span>{words.alertsDiscord}</span>
        <input type="password" autoComplete="off" value={webhook} placeholder={alerts.discord ? words.alertsSet : "https://discord.com/api/webhooks/..."} onChange={(event) => setWebhook(event.target.value)} />
        <small>
          {words.alertsDiscordHint}
          {alerts.discord && removeButton("discordWebhook")}
        </small>
      </label>

      <div className={styles.acts}>
        <button className={styles.dark} type="submit">
          {words.save}
        </button>
        <button className={styles.quiet} type="button" onClick={() => void test()}>
          {words.alertsTest}
        </button>
        <Said text={status} problem={problem} />
        {arrived.length > 0 && (
          <span className={styles.tags} role="status">
            {arrived.map(([name, done]) => (
              <Tag key={name} tone={done ? "good" : "bad"} mark>
                {name}: {done ? words.alertsSent.arrived : words.alertsSent.failed}
              </Tag>
            ))}
          </span>
        )}
      </div>
    </form>
  );
}
