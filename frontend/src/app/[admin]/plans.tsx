"use client";

import { useCallback, useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import type { Language } from "@/lib/i18n";
import { namedPlans } from "@/lib/pages";
import { byPrice, dollarsText, freePlan, numberText, runsText, sizeText } from "@/lib/plans";

import { useAdmin } from "./admin-calls";
import styles from "./admin.module.css";
import type { AdminAnswer } from "./change";
import forms from "./forms.module.css";
import { Tag } from "./forms";
import { waitText } from "./gate-parts";
import { environments, type AdminPlan, type PlansAnswer, type PlanWords } from "./plan-draft";
import { PlanEditor } from "./plan-editor";
import own from "./plans.module.css";

type InUse = { accounts?: number; names?: string[]; subscriptions?: number; gifts?: number; requests?: number; until?: string | number };

const counted = ([one, many]: string[], count: number, language: Language) => (count === 1 ? one : many.replace("{count}", numberText(count, language)));

// The seconds until a moment the server names, as a date or as a number since 1970
function secondsUntil(until: string | number | undefined) {
  const at = typeof until === "number" ? (until < 1e12 ? until * 1000 : until) : Date.parse(until ?? "");

  return Number.isFinite(at) ? Math.max(60, (at - Date.now()) / 1000) : 86400;
}

// Why a plan can't go: who still has it, or that somebody could be paying for it right now
function whyNot(answer: AdminAnswer<InUse>, words: PlanWords, language: Language) {
  const body = answer.body;

  if (body?.error === "plan_sold_lately") {
    return words.soldLately.replace("{time}", waitText(secondsUntil(body.until), language));
  }

  if (body?.error !== "plan_in_use") {
    return words.errors[body?.error ?? ""] ?? words.failed;
  }

  const what = (["accounts", "subscriptions", "gifts", "requests"] as const).filter((one) => (body[one] ?? 0) > 0).map((one) => counted(words[one], body[one] ?? 0, language));
  const list = new Intl.ListFormat(language === "tr" ? "tr-TR" : "en-US");

  return [words.inUse.replace("{what}", list.format(what)), ...(body.names?.length ? [words.inUseBy.replace("{names}", () => list.format(body.names ?? []))] : [])].join(" ");
}

type CardProps = {
  plan: AdminPlan;
  words: PlanWords;
  language: Language;
  full: boolean; // No room for one more plan
  problem: string;
  onEdit: () => void;
  onCopy: () => void;
  onStop: () => void;
  onDelete: () => void;
};

function PlanRow({ plan, words, language, full, problem, onEdit, onCopy, onStop, onDelete }: CardProps) {
  const { limits } = plan;
  const free = plan.id === freePlan;
  const ticks = (count: number, rate: number) => words.withTicks.replace("{count}", numberText(count, language)).replace("{ticks}", String(rate));
  const people = [...(plan.accounts > 0 ? [counted(words.accounts, plan.accounts, language)] : []), ...(plan.subscriptions > 0 ? [counted(words.subscriptions, plan.subscriptions, language)] : [])];
  const numbers: [string, string][] = [
    [words.games, limits.games === null ? words.unlimited : numberText(limits.games, language)],
    [words.saves, sizeText(limits.storageBytes, language)],
    [words.loops, ticks(limits.loops, limits.tickRate)],
    [words.rooms, ticks(limits.rooms, limits.roomTickRate)],
    [words.runs, runsText(limits.runs, language)],
    [words.included, dollarsText(limits.includedCents, language)],
  ];

  return (
    <li className={forms.card}>
      <div className={forms.head}>
        <div className={own.who}>
          <h2>{plan.name}</h2>
          <p>
            {dollarsText(plan.cents, language)} {!free && <small>{words.aMonth}</small>}
          </p>
        </div>
        <div className={forms.tags}>
          {free ? (
            <Tag>{words.free}</Tag>
          ) : (
            <>
              {plan.featured && <Tag>{words.popular}</Tag>}
              <Tag tone={plan.sold ? "good" : "wait"}>{plan.sold ? words.onSale : words.notOnSale}</Tag>
              {environments.map((environment) => {
                const has = Boolean(plan.prices?.[environment]?.month ?? plan.prices?.[environment]?.year);
                const name = words.environments[environment];

                return (
                  <Tag key={environment} tone={has ? "good" : "bad"} mark>
                    {has ? name : words.noCode.replace("{environment}", name)}
                  </Tag>
                );
              })}
            </>
          )}
        </div>
      </div>

      <dl className={own.numbers}>
        {numbers.map(([label, value]) => (
          <div key={label}>
            <dt>{label}</dt>
            <dd>{value}</dd>
          </div>
        ))}
      </dl>

      <div className={forms.head}>
        <span className={forms.soft}>{people.length > 0 ? people.join(", ") : words.nobody}</span>
        <span className={`${forms.acts} ${own.ends}`}>
          {!free && (
            <button className={forms.danger} type="button" onClick={plan.sold ? onStop : onDelete}>
              {plan.sold ? words.stop : words.delete}
            </button>
          )}
          <button className={forms.quiet} type="button" disabled={full} aria-label={`${words.copy}: ${plan.name}`} onClick={onCopy}>
            {words.copy}
          </button>
          <button className={forms.quiet} type="button" aria-label={`${words.edit}: ${plan.name}`} onClick={onEdit}>
            {words.edit}
          </button>
        </span>
      </div>

      {problem && (
        <p className={forms.problem} role="alert">
          {problem}
        </p>
      )}
    </li>
  );
}

type PlansProps = {
  words: PlanWords;
  title: string;
  text: string;
  language: Language;
  onChanged: () => void; // The other pages of the admin side know the plans too
};

/** The plans of the server: who has them, whether they are sold, and the editor of one of them. */
export function Plans({ words, title, text, language, onChanged }: PlansProps) {
  const admin = useAdmin();
  const [known, setKnown] = useState<PlansAnswer | null>(null);
  const [failed, setFailed] = useState(false);
  const [open, setOpen] = useState<{ plan: AdminPlan; fresh: boolean } | null>(null); // As it was opened: a copy goes on when its plan is gone
  const [asking, setAsking] = useState<{ what: "stop" | "delete"; plan: AdminPlan } | null>(null);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState<{ id: string; name: string; text: string } | null>(null);
  const [said, setSaid] = useState("");

  const load = useCallback(async () => {
    const { ok, body } = await admin.get<PlansAnswer>("/api/admin/plans");

    setFailed(!ok || !body);

    if (ok && body) {
      setKnown(body);
    }
  }, [admin]);

  // Somebody else changed something since the page was read
  async function readAgain() {
    await load();
    onChanged();
  }

  useEffect(() => {
    const first = window.setTimeout(() => void load(), 0);

    return () => window.clearTimeout(first);
  }, [load]);

  // What was said about a plan in the list isn't about what is done with it next
  function show(next: { plan: AdminPlan; fresh: boolean } | null) {
    setProblem(null);
    setOpen(next);
  }

  function keep(answer: PlansAnswer) {
    setKnown(answer);
    onChanged();
  }

  async function change({ what, plan }: { what: "stop" | "delete"; plan: AdminPlan }) {
    setPending(true);
    setProblem(null);

    // Stopping needs no codes and no state it was decided on
    const answer = await admin.post<PlansAnswer & InUse>(`/api/admin/plans/${what}`, { id: plan.id, ...(what === "delete" ? { revision: known?.revision } : {}) });

    if (answer.ok && answer.body) {
      keep(answer.body);
    } else if (!answer.cancelled) {
      if (answer.body?.error === "plans_changed" || answer.body?.error === "plan_not_found") {
        await readAgain();
      }

      setProblem({ id: plan.id, name: plan.name, text: whyNot(answer, words, language) });
    }

    setPending(false);
    setAsking(null);
  }

  const heading = (
    <>
      <h1 className={styles.title}>{title}</h1>
      <p className={styles.lead}>{text}</p>
    </>
  );

  if (!known) {
    return (
      <>
        {heading}
        {failed ? (
          <section className={forms.card}>
            <p className={forms.problem} role="alert">
              {words.loadFailed}
            </p>
            <div className={forms.acts}>
              <button className={forms.quiet} type="button" onClick={() => void load()}>
                {words.again}
              </button>
            </div>
          </section>
        ) : (
          <div className={own.list} aria-hidden="true">
            {Array.from({ length: 3 }, (_, index) => (
              <div key={index} className={own.waiting} />
            ))}
          </div>
        )}
      </>
    );
  }

  const plans = byPrice(known.plans);
  const most = known.most ?? 8;
  const full = plans.length >= most;
  const opened = open && (plans.find((plan) => plan.id === open.plan.id) ?? (open.fresh ? open.plan : undefined));
  const gone = (open && !opened && open.plan.name) || (problem && !plans.some((plan) => plan.id === problem.id) && problem.name) || ""; // Somebody else deleted it while it stood here
  const source = plans.find((plan) => plan.id !== freePlan) ?? plans[0]; // What a new plan starts from when nobody said another one
  const stale = namedPlans.filter(({ name, cents }) => !plans.some((plan) => plan.sold && plan.name === name && plan.cents === cents));

  const question = asking && (
    <ConfirmDialog
      title={(asking.what === "stop" ? words.stopTitle : words.deleteTitle).replace("{name}", () => asking.plan.name)}
      text={asking.what === "stop" ? words.stopText : words.deleteText}
      action={asking.what === "stop" ? words.stop : words.delete}
      cancel={words.cancel}
      waiting={words.waiting}
      pending={pending}
      onConfirm={() => void change(asking)}
      onClose={() => setAsking(null)}
    />
  );

  if (opened) {
    return (
      <>
        {problem?.id === opened.id && (
          <p className={forms.problem} role="alert">
            {problem.text}
          </p>
        )}
        <PlanEditor
          key={`${opened.id} ${open.fresh}`}
          plan={opened}
          fresh={open.fresh}
          known={{ ...known, most }}
          words={words}
          language={language}
          onKept={keep}
          onMade={(id, answer) => {
            const made = answer.plans.find((plan) => plan.id === id);

            keep(answer);
            setSaid(made?.sold ? words.madeSold : words.made);
            show(made ? { plan: made, fresh: false } : null);
          }}
          onMoved={readAgain}
          onCopy={() => show({ plan: opened, fresh: true })}
          onStop={() => setAsking({ what: "stop", plan: opened })}
          onBack={() => {
            show(null);
            setSaid("");
          }}
          said={said}
        />
        {question}
      </>
    );
  }

  return (
    <>
      {heading}

      <div className={forms.head}>
        <span className={forms.soft}>
          {[counted(words.plans, plans.length, language), counted(words.accounts, plans.reduce((sum, plan) => sum + plan.accounts, 0), language)].join(", ")}
          {full && `. ${words.most.replace("{count}", String(most))}`}
        </span>
        <button className={forms.dark} type="button" disabled={full || !source} onClick={() => source && show({ plan: source, fresh: true })}>
          {words.new}
        </button>
      </div>

      {gone && (
        <p className={forms.problem} role="alert">
          {words.gone.replace("{name}", () => gone)}
        </p>
      )}

      {stale.length > 0 && (
        <p className={styles.behind} role="status">
          {words.searchPages.replace("{plans}", () => stale.map(({ name, cents }) => `${name} ${dollarsText(cents, "en")}`).join(", "))}
        </p>
      )}

      <ul className={own.list}>
        {plans.map((plan) => (
          <PlanRow
            key={plan.id}
            plan={plan}
            words={words}
            language={language}
            full={full}
            problem={problem?.id === plan.id ? problem.text : ""}
            onEdit={() => show({ plan, fresh: false })}
            onCopy={() => show({ plan, fresh: true })}
            onStop={() => setAsking({ what: "stop", plan })}
            onDelete={() => setAsking({ what: "delete", plan })}
          />
        ))}
      </ul>

      {question}
    </>
  );
}
