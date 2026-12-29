"use client";

import Link from "next/link";
import { useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Segmented } from "@/components/ui/segmented";
import { Select } from "@/components/ui/select";
import type { PlanRequest, User } from "@/lib/auth";

import checkout from "../checkout/checkout.module.css";
import styles from "./apply.module.css";

type ApplyFormProps = {
  user: User;
  plan: string;
  choices: { id: string; name: string }[]; // Plans that are sold, a request can still name one that isn't anymore
  request: PlanRequest | null;
};

const errors: Record<string, string> = {
  invalid_name: "Write your name, and the name of the company for a company.",
  invalid_plan: "Pick a plan.",
  invalid_text: "Tell us what you need the plan for.",
  plan_requests_closed: "Applications are closed right now.",
};

// Asking the admin for a plan instead of paying: the email comes from the account, the name comes filled in and can be changed.
// A request that waits comes back filled in, sending it again changes it
export function ApplyForm({ user, plan, choices, request }: ApplyFormProps) {
  const waiting = request?.status === "pending" ? request : null;
  const [kind, setKind] = useState<"individual" | "company">(waiting?.kind ?? "individual");
  const [name, setName] = useState(waiting?.name ?? user.displayName);
  const [company, setCompany] = useState(waiting?.company ?? "");
  const [wanted, setWanted] = useState(choices.some((choice) => choice.id === waiting?.plan) ? (waiting?.plan ?? plan) : plan);
  const [purpose, setPurpose] = useState(waiting?.purpose ?? "");
  const [message, setMessage] = useState(waiting?.message ?? "");
  const [pending, setPending] = useState(false);
  const [sent, setSent] = useState<PlanRequest | null>(waiting);
  const [problem, setProblem] = useState<string | null>(null);

  async function send(event: React.FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch("/api/plan-requests", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ kind, name, company, plan: wanted, purpose, message }),
      });
      const body = (await response.json().catch(() => ({}))) as { request?: PlanRequest; error?: string };

      if (response.ok && body.request) {
        setSent(body.request);
      } else {
        setProblem(errors[body.error ?? ""] ?? "Couldn't send it. Try again.");
      }
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  const nameOf = (id: string) => choices.find((choice) => choice.id === id)?.name;

  return (
    <div className={checkout.page}>
      <Link className={checkout.back} href="/dashboard/plans">
        <Arrow />
        All plans
      </Link>

      <section className={`${checkout.main} ${styles.card}`} aria-label="Apply for a plan">
        <h1>Apply for a plan</h1>
        <p className={checkout.lead}>Tell us who you are and what you&apos;re building. We review every application and email you the answer.</p>

        {sent && (
          <p className={`${checkout.notice} ${checkout.spaced}`} role="status">
            Your request{nameOf(sent.plan) ? ` for ${nameOf(sent.plan)}` : ""} is in. We&apos;ll email {user.email} once it&apos;s decided; you can still change it below.
          </p>
        )}

        <form className={`${styles.form} ${checkout.spaced}`} onSubmit={(event) => void send(event)}>
          <Segmented
            label="Applying as"
            value={kind}
            options={[
              { id: "individual", label: "Individual" },
              { id: "company", label: "Company" },
            ]}
            onChange={setKind}
          />

          <div className={styles.row}>
            <label className={styles.field}>
              <span>Full name</span>
              <input value={name} maxLength={120} required autoComplete="name" onChange={(event) => setName(event.target.value)} />
            </label>

            {kind === "company" && (
              <label className={styles.field}>
                <span>Company name</span>
                <input value={company} maxLength={120} required autoComplete="organization" onChange={(event) => setCompany(event.target.value)} />
              </label>
            )}
          </div>

          <div className={styles.row}>
            <label className={styles.field}>
              <span>Email</span>
              <input value={user.email} readOnly disabled />
            </label>

            <div className={styles.field}>
              <span>Plan</span>
              <Select label="Plan" value={wanted} options={choices.map((choice) => ({ value: choice.id, label: choice.name }))} onChange={setWanted} />
            </div>
          </div>

          <label className={styles.field}>
            <span>What do you need {nameOf(wanted)} for?</span>
            <input value={purpose} maxLength={500} required placeholder="A multiplayer game in early access, a game jam, a school project..." onChange={(event) => setPurpose(event.target.value)} />
          </label>

          <label className={styles.field}>
            <span>Anything else (optional)</span>
            <textarea value={message} maxLength={2000} rows={4} onChange={(event) => setMessage(event.target.value)} />
          </label>

          {problem && (
            <p className={checkout.problem} role="alert">
              {problem}
            </p>
          )}

          <button className={checkout.pay} type="submit" disabled={pending}>
            {pending ? "One moment..." : sent ? "Update the request" : "Send the request"}
          </button>
        </form>
      </section>
    </div>
  );
}
