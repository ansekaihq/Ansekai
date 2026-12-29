"use client";

import { useCallback, useEffect, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Segmented } from "@/components/ui/segmented";
import { Select } from "@/components/ui/select";
import { toneOf } from "@/lib/format";
import type { Dictionary, Language } from "@/lib/i18n";
import { planName } from "@/lib/plans";

import game from "../dashboard/games/[gameId]/game.module.css";
import { useAdmin } from "./admin-calls";
import { useGivable, usePlans } from "./plans-context";
import pre from "./pre-registrations.module.css";
import styles from "./plan-requests.module.css";

type Words = Dictionary["admin"]["planRequestWords"];
type Status = "pending" | "approved" | "rejected";

type Request = {
  id: string;
  userId: string;
  email: string;
  currentPlan: string;
  kind: "individual" | "company";
  name: string;
  company: string;
  plan: string;
  purpose: string;
  message: string;
  status: Status;
  createdAt: string;
  decidedAt: string | null;
};

type Answer = { requests: Request[]; counts: Record<Status, number>; more: boolean };

// Accounts that asked for a plan with the form, the admin gives it as a gift for some months or turns it away
export function PlanRequests({ words, language, open }: { words: Words; language: Language; open: boolean }) {
  const admin = useAdmin();
  const plans = usePlans();
  const givable = useGivable();
  const [status, setStatus] = useState<Status>("pending");
  const [answer, setAnswer] = useState<Answer | null>(null);
  const [page, setPage] = useState(0);
  const [busy, setBusy] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [gift, setGift] = useState<{ id: string; plan: string; months: number } | null>(null);

  const load = useCallback(
    async (wanted: Status, upTo: number) => {
      const pages: Request[] = [];
      let last: Answer | null = null;

      // A page that grew keeps what was shown, every page up to it comes again after a decision
      for (let index = 0; index <= upTo; index++) {
        const { ok, status, body } = await admin.get<Answer>(`/api/admin/plan-requests?${new URLSearchParams({ status: wanted, page: String(index) })}`);

        if (!ok || !body) {
          throw new Error(`Loading failed with ${status}`);
        }

        last = body;
        pages.push(...body.requests);
      }

      if (last) {
        setAnswer({ ...last, requests: pages });
      }
    },
    [admin],
  );

  useEffect(() => {
    const first = window.setTimeout(() => void load(status, page).catch(() => setProblem(words.loadFailed)), 0);

    return () => window.clearTimeout(first);
  }, [load, status, page, words.loadFailed]);

  async function decide(request: Request, decision: "approve" | "reject") {
    setBusy(request.id);
    setProblem(null);

    const answer = await admin.post(
      "/api/admin/plan-requests/decide",
      decision === "approve" && gift ? { id: request.id, decision, plan: gift.plan, months: gift.months } : { id: request.id, decision },
    );

    if (answer.ok) {
      setGift(null);
    } else if (!answer.cancelled) {
      setProblem(words.errors[answer.body?.error ?? ""] ?? words.failed);
    }

    if (!answer.cancelled) {
      await load(status, page).catch(() => setProblem(words.failed));
    }

    setBusy(null);
  }

  // The plan that was asked for. One that is gone meanwhile makes room for the next dearer one than the account has
  function startGift(request: Request) {
    const now = plans.find((plan) => plan.id === request.currentPlan)?.cents ?? 0;
    const plan = givable.find((one) => one.id === request.plan) ?? givable.find((one) => one.cents > now) ?? givable.at(-1);

    setGift({ id: request.id, plan: plan?.id ?? request.plan, months: 1 });
  }

  const when = (date: string) => new Date(date).toLocaleDateString(language === "tr" ? "tr-TR" : "en-US", { day: "numeric", month: "short", year: "numeric" });
  const counts = answer?.counts;

  return (
    <>
      {!open && <p className={pre.note}>{words.off}</p>}

      <section className={game.card}>
        <div className={pre.head}>
          <Segmented
            label={words.pending}
            value={status}
            options={(["pending", "approved", "rejected"] as const).map((id) => ({ id, label: `${words[id]}${counts ? ` · ${counts[id]}` : ""}` }))}
            onChange={(next) => {
              setStatus(next);
              setPage(0);
              setAnswer(null);
              setGift(null);
            }}
          />
        </div>

        {problem && (
          <p className={game.error} role="alert">
            {problem}
          </p>
        )}

        {!answer && (
          <ul className={game.userList} aria-hidden="true">
            {Array.from({ length: 3 }, (_, index) => (
              <li key={index} className={game.skeleton} />
            ))}
          </ul>
        )}

        {answer?.requests.length === 0 && <p className={game.none}>{words.none}</p>}

        {answer && answer.requests.length > 0 && (
          <ul className={styles.list} aria-label={words[status]}>
            {answer.requests.map((request) => {
              const title = request.kind === "company" ? request.company : request.name;

              return (
                <li key={request.id} className={styles.item}>
                  <div className={styles.top}>
                    <span className={game.avatar} style={{ background: toneOf(title) }} aria-hidden="true">
                      {title[0]?.toUpperCase()}
                    </span>

                    <span className={game.userMain}>
                      <b>{title}</b>
                      <small>
                        {request.kind === "company" ? `${request.name} · ` : ""}
                        {request.email} · {request.decidedAt ? words.decided.replace("{date}", when(request.decidedAt)) : words.asked.replace("{date}", when(request.createdAt))}
                      </small>
                    </span>

                    <span className={pre.method}>{request.kind === "company" ? words.company : words.individual}</span>
                    <span className={pre.method}>
                      {planName(plans, request.currentPlan)} <Arrow to="right" /> {planName(plans, request.plan)}
                    </span>
                  </div>

                  <p className={styles.purpose}>{request.purpose}</p>
                  {request.message && <p className={styles.message}>{request.message}</p>}

                  {request.status === "pending" && gift?.id !== request.id && (
                    <div className={pre.actions}>
                      <button className={pre.approve} type="button" disabled={busy === request.id} onClick={() => startGift(request)}>
                        {words.approve}
                      </button>
                      <button className={pre.reject} type="button" disabled={busy === request.id} onClick={() => void decide(request, "reject")}>
                        {words.reject}
                      </button>
                    </div>
                  )}

                  {gift?.id === request.id && (
                    <div className={styles.gift}>
                      <Select small label={words.plan} value={gift.plan} options={givable.map((plan) => ({ value: plan.id, label: plan.name }))} onChange={(plan) => setGift({ ...gift, plan })} />
                      <label className={styles.months}>
                        <input type="number" min={1} max={120} value={gift.months} onChange={(event) => setGift({ ...gift, months: Math.max(1, Math.min(120, Number(event.target.value) || 1)) })} />
                        <span>{words.months}</span>
                      </label>
                      <button className={pre.approve} type="button" disabled={busy === request.id} onClick={() => void decide(request, "approve")}>
                        {words.give}
                      </button>
                      <button className={pre.reject} type="button" onClick={() => setGift(null)}>
                        {words.cancel}
                      </button>
                    </div>
                  )}
                </li>
              );
            })}
          </ul>
        )}

        {answer?.more && (
          <button className={pre.more} type="button" onClick={() => setPage((known) => known + 1)}>
            {words.more}
          </button>
        )}
      </section>
    </>
  );
}
