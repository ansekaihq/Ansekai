"use client";

import { useCallback, useEffect, useState } from "react";

import { Segmented } from "@/components/ui/segmented";
import { toneOf } from "@/lib/format";
import type { Dictionary, Language } from "@/lib/i18n";

import game from "../dashboard/games/[gameId]/game.module.css";
import styles from "./pre-registrations.module.css";

type Words = Dictionary["admin"]["preWords"];
type Status = "pending" | "approved" | "rejected";

type Request = {
  id: string;
  email: string;
  displayName: string;
  method: "email" | "google";
  status: Status;
  createdAt: string;
  decidedAt: string | null;
};

type Answer = { requests: Request[]; counts: Record<Status, number>; more: boolean };

// Everyone who asked for an account while pre-registration is on, the admin lets them in or turns them away
export function PreRegistrations({ adminPath, words, language, open }: { adminPath: string; words: Words; language: Language; open: boolean }) {
  const [status, setStatus] = useState<Status>("pending");
  const [answer, setAnswer] = useState<Answer | null>(null);
  const [page, setPage] = useState(0);
  const [busy, setBusy] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);

  const load = useCallback(
    async (wanted: Status, upTo: number) => {
      const pages: Request[] = [];
      let last: Answer | null = null;

      // A page that grew keeps what was shown, every page up to it comes again after a decision
      for (let index = 0; index <= upTo; index++) {
        const response = await fetch(`/api/admin/pre-registrations?${new URLSearchParams({ status: wanted, page: String(index) })}`, {
          headers: { "X-Ansekai-Admin": adminPath },
          cache: "no-store",
        });

        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        last = (await response.json()) as Answer;
        pages.push(...last.requests);
      }

      if (last) {
        setAnswer({ ...last, requests: pages });
      }
    },
    [adminPath],
  );

  useEffect(() => {
    const first = window.setTimeout(() => void load(status, page).catch(() => setProblem("Couldn't load the requests. Try again.")), 0);

    return () => window.clearTimeout(first);
  }, [load, status, page]);

  async function decide(request: Request, decision: "approve" | "reject") {
    setBusy(request.id);
    setProblem(null);

    try {
      const response = await fetch("/api/admin/pre-registrations/decide", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ id: request.id, decision }),
      });

      if (!response.ok) {
        const body = (await response.json().catch(() => null)) as { error?: string } | null;

        setProblem(words.errors[body?.error ?? ""] ?? "Couldn't do that. Try again.");
      }

      await load(status, page);
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setBusy(null);
  }

  const when = (date: string) => new Date(date).toLocaleDateString(language === "tr" ? "tr-TR" : "en-US", { day: "numeric", month: "short", year: "numeric" });
  const counts = answer?.counts;

  return (
    <>
      {!open && <p className={styles.note}>{words.off}</p>}

      <section className={game.card}>
        <div className={styles.head}>
          <Segmented
            label={words.pending}
            value={status}
            options={(["pending", "approved", "rejected"] as const).map((id) => ({ id, label: `${words[id]}${counts ? ` · ${counts[id]}` : ""}` }))}
            onChange={(next) => {
              setStatus(next);
              setPage(0);
              setAnswer(null);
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
          <ul className={game.userList} aria-label={words[status]}>
            {answer.requests.map((request) => {
              const name = request.displayName || request.email;

              return (
                <li key={request.id} className={`${game.userRow} ${styles.row}`}>
                  <span className={game.avatar} style={{ background: toneOf(name) }} aria-hidden="true">
                    {name[0]?.toUpperCase()}
                  </span>

                  <span className={game.userMain}>
                    <b>{name}</b>
                    <small>
                      {request.email} · {request.decidedAt ? words.decided.replace("{date}", when(request.decidedAt)) : words.asked.replace("{date}", when(request.createdAt))}
                    </small>
                  </span>

                  <span className={styles.method}>{request.method === "google" ? words.google : words.email}</span>

                  <span className={styles.actions}>
                    {request.status !== "approved" && (
                      <button className={styles.approve} type="button" disabled={busy === request.id} onClick={() => void decide(request, "approve")}>
                        {request.status === "rejected" ? words.letIn : words.approve}
                      </button>
                    )}
                    {request.status === "pending" && (
                      <button className={styles.reject} type="button" disabled={busy === request.id} onClick={() => void decide(request, "reject")}>
                        {words.reject}
                      </button>
                    )}
                  </span>
                </li>
              );
            })}
          </ul>
        )}

        {answer?.more && (
          <button className={styles.more} type="button" onClick={() => setPage((known) => known + 1)}>
            {words.more}
          </button>
        )}
      </section>
    </>
  );
}
