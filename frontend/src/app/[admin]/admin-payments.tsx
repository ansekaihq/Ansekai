"use client";

import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { SwitchRow } from "@/components/ui/switch";
import { pausedNote } from "@/lib/billing";
import type { dictionaries } from "@/lib/i18n";

import styles from "./admin.module.css";
import { AdminPrices } from "./admin-prices";

type Words = (typeof dictionaries)["en"]["admin"];

// Each paid plan that is sold: whether its trial is on, and the trial its prices have in Paddle
type Trials = Record<string, { on: boolean; trial: { interval: string; frequency: number } | null }>;

type Payments = {
  environment: "sandbox" | "production";
  enabled: boolean;
  note: string;
  requests: boolean;
  trials: Trials;
  sandbox: boolean;
  production: boolean;
  adminEmail: boolean;
};

// Where payments run: the sandbox of Paddle to try, production to sell, or off in both. Only an admin with an email moves them, and the email hears of it
export function AdminPayments({ words, adminPath }: { words: Words; adminPath: string }) {
  const [payments, setPayments] = useState<Payments | null>(null);
  const [asking, setAsking] = useState<"sandbox" | "production" | "on" | "off" | null>(null);
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);
  const [note, setNote] = useState("");
  const [noteStatus, setNoteStatus] = useState("");

  useEffect(() => {
    void fetch("/api/admin/payments", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: Payments | null) => {
        setPayments(body);
        setNote(body?.note ?? "");
      });
  }, [adminPath]);

  async function move(change: "sandbox" | "production" | "on" | "off") {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(change === "on" || change === "off" ? { enabled: change === "on" } : { environment: change }),
      });
      const body = (await response.json().catch(() => ({}))) as Payments & { error?: string };

      if (response.ok) {
        setPayments(body);
        setMessage({ text: change === "on" || change === "off" ? words.paymentsTurned : words.paymentsMoved, problem: false });
      } else {
        setMessage({
          text: body.error === "admin_email_required" ? words.paymentsNeedEmail : body.error === "payments_not_configured" ? words.paymentsNotSet : words.failed,
          problem: true,
        });
      }
    } catch {
      setMessage({ text: words.failed, problem: true });
    }

    setPending(false);
    setAsking(null);
  }

  async function saveNote() {
    setNoteStatus(words.saving);

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ note: note.trim() }),
      });

      setNoteStatus(response.ok ? words.saved : words.failed);
    } catch {
      setNoteStatus(words.failed);
    }
  }

  // The form works with payments on or off, so turning it needs no admin email
  async function openRequests(requests: boolean) {
    setPayments((known) => (known ? { ...known, requests } : known));

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ requests }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }
    } catch {
      setPayments((known) => (known ? { ...known, requests: !requests } : known));
      setMessage({ text: words.failed, problem: true });
    }
  }

  // The trial and its length come from the price in Paddle, the admin only turns it on or off for each plan
  async function turnTrial(plan: string, on: boolean) {
    const change = (value: boolean) => (known: Payments | null) => (known ? { ...known, trials: { ...known.trials, [plan]: { ...known.trials[plan], on: value } } } : known);

    setPayments(change(on));

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ trials: { [plan]: on } }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }
    } catch {
      setPayments(change(!on));
      setMessage({ text: words.failed, problem: true });
    }
  }

  function trialLength(trial: { interval: string; frequency: number }) {
    const unit = words.trialUnits[trial.interval] ?? [trial.interval, trial.interval];

    return `${trial.frequency} ${unit[trial.frequency === 1 ? 0 : 1]}`;
  }

  if (!payments) {
    return null;
  }

  const dialog = {
    production: { action: words.paymentsGoLive, text: words.paymentsLiveText },
    sandbox: { action: words.paymentsUseSandbox, text: words.paymentsSandboxText },
    on: { action: words.paymentsTurnOn, text: words.paymentsOnText },
    off: { action: words.paymentsTurnOff, text: words.paymentsOffText },
  };

  const other = payments.environment === "production" ? "sandbox" : "production";
  const ready = payments[other];
  const runningSet = payments[payments.environment];

  return (
    <section className={styles.card}>
      <h2>{words.payments}</h2>
      <p className={styles.hint}>{words.paymentsText}</p>

      <div className={styles.address}>
        <b>{payments.enabled ? (payments.environment === "production" ? words.paymentsLive : words.paymentsSandbox) : words.paymentsOff}</b>
        <p className={styles.hint}>
          {words.paymentsSandboxSet}: {payments.sandbox ? "✓" : "✗"} · {words.paymentsProductionSet}: {payments.production ? "✓" : "✗"}
        </p>
      </div>

      {!payments.adminEmail && <p className={styles.problem}>{words.paymentsNeedEmail}</p>}
      {payments.adminEmail && !ready && <p className={styles.hint}>{words.paymentsNotSet}</p>}

      <div className={styles.saveRow}>
        <button
          className="button"
          type="button"
          disabled={pending || !payments.adminEmail || (!payments.enabled && !runningSet)}
          onClick={() => setAsking(payments.enabled ? "off" : "on")}
        >
          {payments.enabled ? words.paymentsTurnOff : words.paymentsTurnOn}
        </button>
        <button className="button" type="button" disabled={pending || !payments.adminEmail || !ready} onClick={() => setAsking(other)}>
          {other === "production" ? words.paymentsGoLive : words.paymentsUseSandbox}
        </button>
        <span role={message?.problem ? "alert" : "status"} className={message?.problem ? styles.problem : undefined}>
          {message?.text ?? ""}
        </span>
      </div>

      <SwitchRow label={words.planRequestsSwitch} text={words.planRequestsSwitchText} checked={payments.requests} onChange={(checked) => void openRequests(checked)} />

      {Object.entries(payments.trials ?? {}).map(([plan, { on, trial }]) => {
        const name = plan.charAt(0).toUpperCase() + plan.slice(1);

        return (
          <SwitchRow
            key={plan}
            label={words.trialSwitch.replace("{plan}", name)}
            text={trial ? words.trialText.replace("{length}", trialLength(trial)) : words.trialNone.replace("{plan}", name)}
            checked={on && trial !== null}
            onChange={(checked) => void turnTrial(plan, checked)}
          />
        );
      })}

      <AdminPrices words={words} adminPath={adminPath} running={payments.environment} onSaved={(body) => setPayments(body as Payments)} />

      <label className={styles.field}>
        <span>{words.paymentsNote}</span>
        <textarea value={note} maxLength={500} rows={2} placeholder={pausedNote} onChange={(event) => setNote(event.target.value)} />
        <small className={styles.hint}>{words.paymentsNoteHint}</small>
      </label>

      <div className={styles.saveRow}>
        <button className="button" type="button" disabled={noteStatus === words.saving} onClick={() => void saveNote()}>
          {words.save}
        </button>
        <span role="status">{noteStatus}</span>
      </div>

      {asking && (
        <ConfirmDialog
          title={dialog[asking].action}
          text={dialog[asking].text}
          action={dialog[asking].action}
          cancel={words.cancel}
          pending={pending}
          onClose={() => setAsking(null)}
          onConfirm={() => void move(asking)}
        />
      )}
    </section>
  );
}
