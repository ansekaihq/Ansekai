"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { SwitchRow } from "@/components/ui/switch";
import { pausedNote } from "@/lib/billing";
import type { dictionaries } from "@/lib/i18n";

import { useAdmin } from "./admin-calls";
import styles from "./forms.module.css";
import { Said, Tag, WaitingCard } from "./forms";

type Words = (typeof dictionaries)["en"]["admin"];

type Payments = {
  environment: "sandbox" | "production";
  enabled: boolean;
  note: string;
  requests: boolean;
  sandbox: boolean;
  production: boolean;
  adminEmail: boolean;
};

type Move = "sandbox" | "production" | "on" | "off";

// Where payments run: the sandbox of Paddle to try, production to sell, or off in both. Only an admin with an email moves them, and the email hears of it.
// The price codes and the trials are a part of each plan and stand on the page Plans
export function AdminPayments({ words }: { words: Words }) {
  const admin = useAdmin();
  const [payments, setPayments] = useState<Payments | null>(null);
  const [missing, setMissing] = useState(false);
  const [asking, setAsking] = useState<Move | null>(null);
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);
  const [note, setNote] = useState("");
  const [copied, setCopied] = useState(false);
  const [noteStatus, setNoteStatus] = useState<{ text: string; problem: boolean }>({ text: "", problem: false });

  useEffect(() => {
    void admin.get<Payments>("/api/admin/payments").then(({ ok, body }) => {
      if (ok && body) {
        setPayments(body);
        setNote(body.note ?? "");
      } else {
        setMissing(true);
      }
    });
  }, [admin]);

  const change = (body: object) => admin.post<Payments>("/api/admin/payments", body);

  async function move(to: Move) {
    setPending(true);
    setMessage(null);

    const turned = to === "on" || to === "off";
    const answer = await change(turned ? { enabled: to === "on" } : { environment: to });

    if (answer.ok && answer.body) {
      setPayments(answer.body);
      setMessage({ text: turned ? words.paymentsTurned : words.paymentsMoved, problem: false });
    } else if (!answer.cancelled) {
      setMessage({ text: answer.body?.error === "payments_not_configured" ? words.paymentsNotSet : words.failed, problem: true });
    }

    setPending(false);
    setAsking(null);
  }

  async function saveNote() {
    setNoteStatus({ text: words.saving, problem: false });

    const answer = await change({ note: note.trim() });

    setNoteStatus(answer.cancelled ? { text: "", problem: false } : { text: answer.ok ? words.saved : words.failed, problem: !answer.ok });
  }

  // The form works with payments on or off, so turning it needs no admin email
  async function openRequests(requests: boolean) {
    setPayments((known) => known && { ...known, requests });

    const answer = await change({ requests });

    if (!answer.ok) {
      setPayments((known) => known && { ...known, requests: !requests });
      setMessage(answer.cancelled ? null : { text: words.failed, problem: true });
    }
  }

  if (!payments) {
    return <WaitingCard title={words.payments} failed={missing} words={words} />;
  }

  const dialog = {
    production: { action: words.paymentsGoLive, text: words.paymentsLiveText },
    sandbox: { action: words.paymentsUseSandbox, text: words.paymentsSandboxText },
    on: { action: words.paymentsTurnOn, text: words.paymentsOnText },
    off: { action: words.paymentsTurnOff, text: words.paymentsOffText },
  };

  const other = payments.environment === "production" ? "sandbox" : "production";
  const link = `${window.location.origin}/pay`; // The card is only drawn once the browser has the payments
  const ready = payments[other];
  const runningSet = payments[payments.environment];

  return (
    <section className={styles.card}>
      <div className={styles.head}>
        <h2>{words.payments}</h2>
        <div className={styles.tags}>
          {(["sandbox", "production"] as const).map((environment) => (
            <Tag key={environment} tone={payments[environment] ? "good" : "bad"} mark>
              {words.paymentsKeys[environment][payments[environment] ? 1 : 0]}
            </Tag>
          ))}
        </div>
      </div>

      <div className={styles.line}>
        <span>
          <b>{payments.enabled ? (payments.environment === "production" ? words.paymentsLive : words.paymentsSandbox) : words.paymentsOff}</b>
          <small>{words.paymentsRuns[payments.enabled ? payments.environment : "off"]}</small>
        </span>
        <span className={styles.acts}>
          <button className={styles.white} type="button" disabled={pending || !payments.adminEmail || (!payments.enabled && !runningSet)} onClick={() => setAsking(payments.enabled ? "off" : "on")}>
            {payments.enabled ? words.paymentsTurnOff : words.paymentsTurnOn}
          </button>
          <button className={styles.dark} type="button" disabled={pending || !payments.adminEmail || !ready} onClick={() => setAsking(other)}>
            {other === "production" ? words.paymentsGoLive : words.paymentsUseSandbox}
          </button>
        </span>
      </div>

      {!payments.adminEmail && <p className={styles.problem}>{words.paymentsNeedEmail}</p>}
      {payments.adminEmail && !ready && <p className={styles.soft}>{words.paymentsNotSet}</p>}
      {message && <Said text={message.text} problem={message.problem} />}

      <div className={styles.line}>
        <span>
          <b>{words.paymentsPrices}</b>
          <small>{words.paymentsPricesText}</small>
        </span>
        <Link className={styles.white} href={`/${admin.path}/plans`}>
          {words.paymentsOpenPlans}
        </Link>
      </div>

      <div className={styles.line}>
        <span>
          <b>{words.paymentsLink}</b>
          <small>{words.paymentsLinkText}</small>
          <code className={styles.address}>{link}</code>
        </span>
        <button className={styles.white} type="button" onClick={() => void navigator.clipboard.writeText(link).then(() => setCopied(true))}>
          <span aria-live="polite">{copied ? words.copied : words.copy}</span>
        </button>
      </div>

      <h3>{words.paymentsOptions}</h3>
      <SwitchRow label={words.planRequestsSwitch} text={words.planRequestsSwitchText} checked={payments.requests} onChange={(checked) => void openRequests(checked)} />

      <label className={styles.field}>
        <span>{words.paymentsNote}</span>
        <textarea value={note} maxLength={500} rows={3} placeholder={pausedNote} onChange={(event) => setNote(event.target.value)} />
        <small>{words.paymentsNoteHint}</small>
      </label>

      <div className={styles.acts}>
        <button className={styles.dark} type="button" disabled={noteStatus.text === words.saving} onClick={() => void saveNote()}>
          {words.paymentsSaveNote}
        </button>
        <Said {...noteStatus} />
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
