"use client";

import { useCallback, useEffect, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { SwitchRow } from "@/components/ui/switch";
import { toneOf } from "@/lib/format";
import type { Dictionary, Language } from "@/lib/i18n";
import { plans } from "@/lib/site-data";

import game from "../dashboard/games/[gameId]/game.module.css";
import styles from "./admin-mail.module.css";
import pre from "./pre-registrations.module.css";

type Words = Dictionary["admin"]["mailWords"];

type MailRequest = { userId: string; email: string; plan: string; wanted: number; purpose: string; createdAt: string; limit: number };

type Sender = {
  userId: string;
  email: string;
  names: string[];
  day: number;
  limit: number | null;
  plan: string;
  today: number;
  week: number;
  bounced: number;
  complained: number;
  stopped: "texts" | "all" | null;
  why: string;
};

type View = {
  configured: boolean;
  region: string;
  domain: string;
  on: boolean;
  checkedAt: string | null;
  checking: boolean;
  check: { at: string; sent: boolean; bounce: boolean; complaint: boolean; problem: string } | null;
  week: { sent: number; bounced: number; complained: number };
  account: { day: number; second: number; sent: number; standing: string } | null;
  trouble: string | null;
  holdUnproven: boolean;
  strangersOff: boolean; // Amazon stopped the tenant of codes to new addresses
  holdTexts: boolean;
  deaf: boolean;
  requests: MailRequest[];
  senders: Sender[];
  more: boolean;
  promised: number;
};

type Asked = { kind: "off" } | { kind: "stop"; sender: Sender } | { kind: "name"; sender: Sender; name: string };

const askEvery = 2000; // Milliseconds between two looks while a check runs

// How to lift a stop of Amazon: only our own status can be set back, and only somebody with rights in the AWS account may do it
const liftCommand = (region: string, tenant: string) =>
  `aws sesv2 update-reputation-entity-customer-managed-status --region ${region} --reputation-entity-type RESOURCE --sending-status REINSTATED --reputation-entity-reference "$(aws sesv2 get-tenant --region ${region} --tenant-name ${tenant} --query Tenant.TenantArn --output text)"`;

// Addresses of ours for the mails of games: whether they go out, how much Amazon takes, who sends, and who asked for more
export function AdminMail({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const [view, setView] = useState<View | null>(null);
  const [senders, setSenders] = useState<Sender[]>([]);
  const [page, setPage] = useState(0);
  const [busy, setBusy] = useState(false);
  const [problem, setProblem] = useState("");
  const [said, setSaid] = useState("");
  const [asked, setAsked] = useState<Asked | null>(null);
  const [mailbox, setMailbox] = useState("");
  const locale = language === "tr" ? "tr-TR" : "en-US";
  const number = (value: number) => value.toLocaleString(locale);
  const percent = (part: number, whole: number) => (whole === 0 ? 0 : part / whole).toLocaleString(locale, { style: "percent", maximumFractionDigits: 2 });
  const when = (date: string) => new Date(date).toLocaleString(locale, { day: "numeric", month: "short", hour: "2-digit", minute: "2-digit" });

  const load = useCallback(
    async (upTo: number) => {
      const response = await fetch(`/api/admin/mail?page=${upTo}`, { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      const answer = (await response.json()) as View;

      setView(answer);
      setSenders((known) => (upTo === 0 ? answer.senders : [...known.filter((one) => !answer.senders.some((other) => other.userId === one.userId)), ...answer.senders]));
    },
    [adminPath],
  );

  useEffect(() => {
    const first = window.setTimeout(() => void load(page).catch(() => setProblem(words.loadFailed)), 0);

    return () => window.clearTimeout(first);
  }, [load, page, words.loadFailed]);

  // A check takes until both of its mails came back
  useEffect(() => {
    if (!view?.checking) {
      return;
    }

    const next = window.setTimeout(() => void load(0).catch(() => setView((known) => known && { ...known })), askEvery);

    return () => window.clearTimeout(next);
  }, [view, load]);

  async function change(route: string, body: object, done = ""): Promise<boolean> {
    setBusy(true);
    setProblem("");
    setSaid("");

    try {
      const response = await fetch(`/api/admin/mail/${route}`, { method: "POST", headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath }, body: JSON.stringify(body) });
      const answer = await response.json().catch(() => null);

      if (!response.ok) {
        setProblem(words.errors[answer?.error ?? ""] ?? words.failed);
        return false;
      }

      setView(answer as View);
      setSenders((answer as View).senders);
      setPage(0);
      setSaid(done);
      return true;
    } catch {
      setProblem(words.failed);
      return false;
    } finally {
      setBusy(false);
    }
  }

  if (!view) {
    return problem ? (
      <p className={game.error} role="alert">
        {problem}
      </p>
    ) : (
      <div className={game.skeleton} aria-hidden="true" />
    );
  }

  if (!view.configured) {
    return (
      <section className={game.card}>
        <h2>{words.missingTitle}</h2>
        <p className={styles.text}>{words.missingText}</p>
      </section>
    );
  }

  const check = view.check;
  const steps = check ? [check.sent, check.bounce, check.complaint] : [];
  const share = view.account && view.account.day > 0 ? Math.min(100, (view.account.sent / view.account.day) * 100) : 0;

  async function confirm() {
    if (!asked) {
      return;
    }

    await (asked.kind === "off" ? change("switch", { on: false }) : asked.kind === "stop" ? change("stop", { userId: asked.sender.userId, stopped: true }) : change("name", { name: asked.name }));
    setAsked(null);
  }

  return (
    <>
      {problem && (
        <p className={game.error} role="alert">
          {problem}
        </p>
      )}
      {said && (
        <p className={styles.said} role="status">
          {said}
        </p>
      )}

      <section className={game.card}>
        <SwitchRow
          label={words.switch}
          text={view.on ? words.switchOn.replace("{domain}", view.domain) : view.checkedAt ? words.switchOff : words.switchFirst}
          checked={view.on}
          onChange={(on) => (on ? void change("switch", { on }) : setAsked({ kind: "off" }))}
        />

        {view.trouble && <p className={styles.bad}>{view.trouble}</p>}
        {view.deaf && <p className={styles.bad}>{words.deaf}</p>}
        {view.account && view.account.standing !== "HEALTHY" && <p className={styles.bad}>{words.standing.replace("{standing}", view.account.standing)}</p>}
        {(view.holdTexts || view.holdUnproven) && (
          <div className={styles.bad}>
            <p>{view.holdTexts ? words.holdTexts : words.holdUnproven}</p>
            <button type="button" disabled={busy} onClick={() => void change("counts", {})}>
              {words.looked}
            </button>
          </div>
        )}

        {view.strangersOff && (
          <div className={`${styles.bad} ${styles.command}`}>
            <p>{words.strangersOff}</p>
            <code>{liftCommand(view.region, "strangers")}</code>
          </div>
        )}

        <div className={styles.checkRow}>
          <div>
            <h3>{words.check}</h3>
            <p className={styles.text}>{view.checkedAt ? words.checked.replace("{date}", when(view.checkedAt)) : words.checkText}</p>
          </div>
          <button className={pre.approve} type="button" disabled={busy || view.checking} onClick={() => void change("check", {})}>
            {view.checking ? words.checking : words.checkNow}
          </button>
        </div>

        {check && (
          <ul className={styles.steps}>
            {words.steps.map((step, index) => (
              <li key={step} data-done={steps[index]}>
                <i aria-hidden="true">
                  <svg viewBox="0 0 24 24">{steps[index] ? <path d="M6 12.5l4 4 8-9" /> : view.checking ? <path d="M12 7v5l3 2" /> : <path d="M8 8l8 8M16 8l-8 8" />}</svg>
                </i>
                {step}
                <span className={styles.hidden}>{steps[index] ? words.stepDone : words.stepOpen}</span>
              </li>
            ))}
          </ul>
        )}
        {check?.problem && <p className={styles.bad}>{check.problem}</p>}
      </section>

      <section className={game.card}>
        <h2>{words.today}</h2>
        {view.account ? (
          <>
            <span className={styles.bar} role="img" aria-label={words.ofDay.replace("{sent}", number(view.account.sent)).replace("{day}", number(view.account.day))}>
              {view.account.sent > 0 && <i data-high={share >= 80} style={{ width: `${share}%` }} />}
            </span>
            <p className={styles.text}>{words.ofDay.replace("{sent}", number(view.account.sent)).replace("{day}", number(view.account.day))}</p>
          </>
        ) : (
          <p className={styles.text}>{words.noAccount}</p>
        )}

        <dl className={styles.numbers}>
          <div>
            <dt>{words.week}</dt>
            <dd>{number(view.week.sent)}</dd>
          </div>
          <div data-high={view.week.sent > 0 && view.week.bounced / view.week.sent >= 0.03}>
            <dt>{words.bounced}</dt>
            <dd>{percent(view.week.bounced, view.week.sent)}</dd>
          </div>
          <div data-high={view.week.sent > 0 && view.week.complained / view.week.sent >= 0.001}>
            <dt>{words.complained}</dt>
            <dd>{percent(view.week.complained, view.week.sent)}</dd>
          </div>
          <div>
            <dt>{words.promised}</dt>
            <dd>{number(view.promised)}</dd>
          </div>
        </dl>
        <p className={styles.text}>{words.limits}</p>
      </section>

      {view.requests.length > 0 && (
        <section className={game.card}>
          <h2>{words.requests}</h2>
          <ul className={styles.list}>
            {view.requests.map((request) => (
              <RequestRow key={request.userId} request={request} words={words} busy={busy} number={number} when={when} onDecide={(body) => change("decide", { userId: request.userId, ...body })} />
            ))}
          </ul>
        </section>
      )}

      <section className={game.card}>
        <h2>{words.senders}</h2>
        {senders.length === 0 && <p className={game.none}>{words.nobody}</p>}
        <ul className={styles.list}>
          {senders.map((sender) => (
            <SenderRow
              key={`${sender.userId}${sender.limit}`}
              sender={sender}
              view={view}
              words={words}
              busy={busy}
              number={number}
              percent={percent}
              onAsk={setAsked}
              onGo={() => change("stop", { userId: sender.userId, stopped: false })}
              onLimit={(perDay) => change("limit", { userId: sender.userId, perDay })}
            />
          ))}
        </ul>
        {view.more && (
          <button className={pre.more} type="button" onClick={() => setPage((known) => known + 1)}>
            {words.more}
          </button>
        )}
      </section>

      <section className={game.card}>
        <h2>{words.mailbox}</h2>
        <p className={styles.text}>{words.mailboxText}</p>
        <form
          className={styles.inline}
          onSubmit={async (event: FormEvent) => {
            event.preventDefault();

            if (await change("mailbox", { address: mailbox.trim() }, words.mailboxDone)) {
              setMailbox("");
            }
          }}
        >
          <input type="email" required maxLength={254} aria-label={words.address} placeholder="player@example.com" value={mailbox} onChange={(event) => setMailbox(event.target.value)} />
          <button className={pre.approve} type="submit" disabled={busy}>
            {words.mailboxOpen}
          </button>
        </form>
      </section>

      {asked && (
        <ConfirmDialog
          title={asked.kind === "off" ? words.offTitle : asked.kind === "stop" ? words.stopTitle : words.nameTitle}
          subject={asked.kind === "off" ? undefined : asked.kind === "stop" ? asked.sender.email : `${asked.name}@${view.domain}`}
          text={asked.kind === "off" ? words.offText : asked.kind === "stop" ? words.stopText : words.nameText}
          action={asked.kind === "off" ? words.offAction : asked.kind === "stop" ? words.stop : words.nameAction}
          cancel={words.cancel}
          waiting={words.waiting}
          pending={busy}
          onConfirm={() => void confirm()}
          onClose={() => setAsked(null)}
        />
      )}
    </>
  );
}

const planName = (id: string) => plans.find((plan) => plan.id === id)?.name ?? id;

type RequestRowProps = { request: MailRequest; words: Words; busy: boolean; number: (value: number) => string; when: (date: string) => string; onDecide: (body: object) => Promise<boolean> };

function RequestRow({ request, words, busy, number, when, onDecide }: RequestRowProps) {
  const [granted, setGranted] = useState(String(request.wanted));

  return (
    <li className={styles.item}>
      <div className={styles.top}>
        <span className={game.avatar} style={{ background: toneOf(request.email) }} aria-hidden="true">
          {request.email[0]?.toUpperCase()}
        </span>
        <span className={game.userMain}>
          <b>{words.wants.replace("{wanted}", number(request.wanted))}</b>
          <small>
            {request.email} · {planName(request.plan)} · {when(request.createdAt)}
          </small>
        </span>
      </div>
      <p className={styles.purpose}>{request.purpose}</p>
      <form
        className={styles.decide}
        onSubmit={(event) => {
          event.preventDefault();
          void onDecide({ decision: "approve", granted: Number(granted) });
        }}
      >
        <label>
          <input type="number" min={(plans.find((plan) => plan.id === request.plan)?.mailsADay ?? 0) + 1} max={10000000} required value={granted} onChange={(event) => setGranted(event.target.value)} />
          <span>{words.aDay}</span>
        </label>
        <button className={pre.approve} type="submit" disabled={busy}>
          {words.give}
        </button>
        <button className={pre.reject} type="button" disabled={busy} onClick={() => void onDecide({ decision: "reject" })}>
          {words.reject}
        </button>
      </form>
    </li>
  );
}

type SenderRowProps = {
  sender: Sender;
  view: View;
  words: Words;
  busy: boolean;
  number: (value: number) => string;
  percent: (part: number, whole: number) => string;
  onAsk: (asked: Asked) => void;
  onGo: () => Promise<boolean>;
  onLimit: (perDay: number | null) => Promise<boolean>;
};

function SenderRow({ sender, view, words, busy, number, percent, onAsk, onGo, onLimit }: SenderRowProps) {
  const [open, setOpen] = useState(false);
  const [limit, setLimit] = useState(String(sender.limit ?? sender.day));
  const [copied, setCopied] = useState(false);
  const command = liftCommand(view.region, `u-${sender.userId}`);

  return (
    <li className={styles.item}>
      <button className={styles.fold} type="button" aria-expanded={open} onClick={() => setOpen(!open)}>
        <span className={game.avatar} style={{ background: toneOf(sender.email) }} aria-hidden="true">
          {sender.email[0]?.toUpperCase()}
        </span>
        <span className={game.userMain}>
          <b>{sender.email}</b>
          <small>
            {planName(sender.plan)} · {words.ofDay.replace("{sent}", number(sender.today)).replace("{day}", number(sender.day))}
          </small>
        </span>
        {sender.stopped && <span className={styles.stopped}>{sender.stopped === "all" ? words.stoppedAll : words.stoppedTexts}</span>}
        <svg className={styles.chevron} viewBox="0 0 24 24" aria-hidden="true">
          <path d="M7 10l5 5 5-5" />
        </svg>
      </button>

      {open && (
        <div className={styles.inside}>
          <p className={styles.text}>
            {words.weekLine.replace("{sent}", number(sender.week)).replace("{bounced}", percent(sender.bounced, sender.week)).replace("{complained}", percent(sender.complained, sender.week))}
          </p>
          {sender.stopped && <p className={styles.bad}>{words.why[sender.why] ?? words.why.admin}</p>}
          {sender.why === "amazon" && (
            <div className={styles.command}>
              <p>{words.lift}</p>
              <code>{command}</code>
              <button
                type="button"
                onClick={() => {
                  void navigator.clipboard.writeText(command).then(() => setCopied(true));
                }}
              >
                {copied ? words.copied : words.copy}
              </button>
            </div>
          )}

          {sender.names.length > 0 && (
            <ul className={styles.names}>
              {sender.names.map((name) => (
                <li key={name}>
                  {name}@{view.domain}
                  <button type="button" aria-label={words.takeName.replace("{name}", name)} title={words.takeName.replace("{name}", name)} onClick={() => onAsk({ kind: "name", sender, name })}>
                    ×
                  </button>
                </li>
              ))}
            </ul>
          )}

          <form
            className={styles.decide}
            onSubmit={(event) => {
              event.preventDefault();
              void onLimit(Number(limit));
            }}
          >
            <label>
              <input type="number" min={(plans.find((plan) => plan.id === sender.plan)?.mailsADay ?? 0) + 1} max={10000000} required value={limit} onChange={(event) => setLimit(event.target.value)} />
              <span>{words.aDay}</span>
            </label>
            <button className={pre.approve} type="submit" disabled={busy}>
              {words.setLimit}
            </button>
            {sender.limit !== null && (
              <button className={pre.reject} type="button" disabled={busy} onClick={() => void onLimit(null)}>
                {words.planLimit}
              </button>
            )}
            {sender.stopped && sender.why !== "amazon" ? (
              <button className={pre.reject} type="button" disabled={busy} onClick={() => void onGo()}>
                {words.go}
              </button>
            ) : (
              !sender.stopped && (
                <button className={pre.reject} type="button" disabled={busy} onClick={() => onAsk({ kind: "stop", sender })}>
                  {words.stop}
                </button>
              )
            )}
          </form>
        </div>
      )}
    </li>
  );
}
