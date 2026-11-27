"use client";

import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import type { dictionaries } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

type Payments = { environment: "sandbox" | "production"; sandbox: boolean; production: boolean; adminEmail: boolean };

// Where payments run: the sandbox of Paddle to try, production to sell. Only an admin with an email moves them, and the email hears of it
export function AdminPayments({ words, adminPath }: { words: Words; adminPath: string }) {
  const [payments, setPayments] = useState<Payments | null>(null);
  const [asking, setAsking] = useState<"sandbox" | "production" | null>(null);
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  useEffect(() => {
    void fetch("/api/admin/payments", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: Payments | null) => setPayments(body));
  }, [adminPath]);

  async function move(environment: "sandbox" | "production") {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ environment }),
      });
      const body = (await response.json().catch(() => ({}))) as Payments & { error?: string };

      if (response.ok) {
        setPayments(body);
        setMessage({ text: words.paymentsMoved, problem: false });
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

  if (!payments) {
    return null;
  }

  const other = payments.environment === "production" ? "sandbox" : "production";
  const ready = payments[other];

  return (
    <section className={styles.card}>
      <h2>{words.payments}</h2>
      <p className={styles.hint}>{words.paymentsText}</p>

      <div className={styles.address}>
        <b>{payments.environment === "production" ? words.paymentsLive : words.paymentsSandbox}</b>
        <p className={styles.hint}>
          {words.paymentsSandboxSet}: {payments.sandbox ? "✓" : "✗"} · {words.paymentsProductionSet}: {payments.production ? "✓" : "✗"}
        </p>
      </div>

      {!payments.adminEmail && <p className={styles.problem}>{words.paymentsNeedEmail}</p>}
      {payments.adminEmail && !ready && <p className={styles.hint}>{words.paymentsNotSet}</p>}

      <div className={styles.saveRow}>
        <button className="button" type="button" disabled={pending || !payments.adminEmail || !ready} onClick={() => setAsking(other)}>
          {other === "production" ? words.paymentsGoLive : words.paymentsUseSandbox}
        </button>
        <span role={message?.problem ? "alert" : "status"} className={message?.problem ? styles.problem : undefined}>
          {message?.text ?? ""}
        </span>
      </div>

      {asking && (
        <ConfirmDialog
          title={asking === "production" ? words.paymentsGoLive : words.paymentsUseSandbox}
          text={asking === "production" ? words.paymentsLiveText : words.paymentsSandboxText}
          action={asking === "production" ? words.paymentsGoLive : words.paymentsUseSandbox}
          cancel={words.cancel}
          pending={pending}
          onClose={() => setAsking(null)}
          onConfirm={() => void move(asking)}
        />
      )}
    </section>
  );
}
