"use client";

import { useEffect, useState } from "react";

import type { Dictionary, Language } from "@/lib/i18n";

import styles from "./revenue.module.css";

type Words = Dictionary["admin"]["revenueWords"];
type Kind = "plan" | "overage" | "balance" | "other";
type Sum = { currency: string; payments: number; grossCents: number; feeCents: number; earningsCents: number; refundedCents: number };
type Revenue = {
  environment: "sandbox" | "production";
  since: string | null;
  total: Partial<Record<Kind, Sum[]>>;
  month: Partial<Record<Kind, Sum[]>>;
  expected: { renewalsCents: number; usageCents: number };
  balance: { addedCents: number; spentCents: number; refundedCents: number; heldCents: number; accounts: number; giftCents?: number };
};

const kinds: Kind[] = ["plan", "overage", "balance", "other"];

// What came in through Paddle and what the balance holds, next to what the servers cost
export function Revenue({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const [revenue, setRevenue] = useState<Revenue | null>(null);

  useEffect(() => {
    void fetch("/api/admin/revenue", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((body: Revenue | null) => setRevenue(body));
  }, [adminPath]);

  if (!revenue) {
    return null;
  }

  const money = (cents: number, currency = "USD") =>
    new Intl.NumberFormat(language === "tr" ? "tr-TR" : "en-US", { style: "currency", currency: currency || "USD", maximumFractionDigits: 2 }).format(cents / 100);

  // A period by what it was for, one line for each currency Paddle paid in
  const table = (period: Partial<Record<Kind, Sum[]>>) => {
    const lines = kinds.flatMap((kind) => (period[kind] ?? []).map((sum) => ({ kind, ...sum })));
    const usd = lines.filter((line) => line.currency === "USD" || !line.currency);
    const net = usd.reduce((all, line) => all + line.earningsCents - line.refundedCents, 0);

    return (
      <>
        <strong className={styles.big}>{money(net)}</strong>
        <small className={styles.hint}>{words.netText}</small>
        {lines.length === 0 ? (
          <p className={styles.hint}>{words.none}</p>
        ) : (
          <table className={styles.table}>
            <thead>
              <tr>
                <th scope="col" />
                <th scope="col">{words.gross}</th>
                <th scope="col">{words.refunded}</th>
                <th scope="col">{words.net}</th>
              </tr>
            </thead>
            <tbody>
              {lines.map((line) => (
                <tr key={`${line.kind}${line.currency}`}>
                  <th scope="row">
                    {words.kinds[line.kind]}
                    <small>
                      {line.payments} {words.payments}
                    </small>
                  </th>
                  <td>{money(line.grossCents, line.currency)}</td>
                  <td>{line.refundedCents > 0 ? `−${money(line.refundedCents, line.currency)}` : "—"}</td>
                  <td>{money(line.earningsCents - line.refundedCents, line.currency)}</td>
                </tr>
              ))}
            </tbody>
          </table>
        )}
      </>
    );
  };

  return (
    <section className={styles.card}>
      <div className={styles.head}>
        <h2>{words.title}</h2>
        {revenue.environment === "sandbox" && <span className={styles.badge}>{words.sandbox}</span>}
      </div>
      <p className={styles.hint}>{words.text}</p>

      <div className={styles.grid}>
        <div className={styles.panel}>
          <h3>{words.month}</h3>
          {table(revenue.month)}
          <p className={styles.expected}>
            {words.expected}: {money(revenue.expected.renewalsCents)} {words.renewals} · {money(revenue.expected.usageCents)} {words.usage}
          </p>
        </div>

        <div className={styles.panel}>
          <h3>
            {words.total}
            {revenue.since && <small> · {new Date(revenue.since).toLocaleDateString(language === "tr" ? "tr-TR" : "en-GB", { day: "numeric", month: "long", year: "numeric" })}</small>}
          </h3>
          {table(revenue.total)}
        </div>
      </div>

      <div className={styles.balance}>
        <div className={styles.held}>
          <span>{words.held}</span>
          <strong>{money(revenue.balance.heldCents)}</strong>
          <small>{words.heldText}</small>
        </div>
        <dl>
          <div>
            <dt>{words.added}</dt>
            <dd>{money(revenue.balance.addedCents)}</dd>
          </div>
          <div>
            <dt>{words.spent}</dt>
            <dd>{money(revenue.balance.spentCents)}</dd>
          </div>
          <div>
            <dt>{words.given}</dt>
            <dd>{money(revenue.balance.refundedCents)}</dd>
          </div>
          <div>
            <dt>{words.accounts}</dt>
            <dd>{revenue.balance.accounts}</dd>
          </div>
          {(revenue.balance.giftCents ?? 0) > 0 && (
            <div>
              <dt>{words.gifts}</dt>
              <dd>{money(revenue.balance.giftCents ?? 0)}</dd>
            </div>
          )}
        </dl>
      </div>
    </section>
  );
}
